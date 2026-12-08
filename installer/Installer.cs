using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.Compression;
using System.Reflection;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;

namespace DrawItSetup
{
    internal enum InstallScope
    {
        AllUsers,    // Program Files + HKLM, needs admin rights
        CurrentUser  // %LOCALAPPDATA%\Programs + HKCU, no admin rights
    }

    internal sealed class ExistingInstall
    {
        public InstallScope Scope;
        public string Dir;
        public string Version;
        public bool HasStartMenu;
        public bool HasDesktop;

        /// <summary>Below 0: the installed version is older (update). 0: same version. Above 0: newer is installed.</summary>
        public int CompareToSetup
        {
            get { return Installer.CompareVersions(Version, Product.Version); }
        }
    }

    internal sealed class InstallOptions
    {
        // "Only me" by default: no administrator prompt, and the in-game updater can update it silently.
        public InstallScope Scope = InstallScope.CurrentUser;
        public string InstallDir;
        public bool StartMenu = true;
        public bool Desktop = true;
        public bool Launch = true;
        public ExistingInstall Existing;

        public static string DefaultDir(InstallScope scope)
        {
            return scope == InstallScope.AllUsers
                ? Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), Product.Name)
                : Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Programs", Product.Name);
        }

        public static InstallOptions Create(SetupArgs a)
        {
            var o = new InstallOptions();
            ExistingInstall ex = Installer.FindExisting(a.AllUsers);
            o.Existing = ex;
            if (ex != null)
            {
                // Updating: keep the existing location and the earlier choices.
                o.Scope = ex.Scope;
                o.InstallDir = ex.Dir;
                o.StartMenu = ex.HasStartMenu;
                o.Desktop = ex.HasDesktop;
            }
            else
            {
                if (a.AllUsers.HasValue) o.Scope = a.AllUsers.Value ? InstallScope.AllUsers : InstallScope.CurrentUser;
                if (!string.IsNullOrEmpty(a.Dir)) o.InstallDir = Path.GetFullPath(a.Dir).TrimEnd('\\');
            }
            if (string.IsNullOrEmpty(o.InstallDir)) o.InstallDir = DefaultDir(o.Scope);
            if (a.StartMenu.HasValue) o.StartMenu = a.StartMenu.Value;
            if (a.Desktop.HasValue) o.Desktop = a.Desktop.Value;
            o.Launch = !a.NoLaunch;
            return o;
        }
    }

    /// <summary>Does the actual install and uninstall work: files, registry, shortcuts.</summary>
    internal sealed class Installer
    {
        private const string UninstallKey = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\" + Product.UninstallKeyName;
        private const string AppPathsKey = @"Software\Microsoft\Windows\CurrentVersion\App Paths\" + Product.ExeName;
        private const string PayloadName = "Game.zip";
        /// <summary>Top-level files and folders that belong to the game (everything else in the folder is left alone).</summary>
        private static readonly string[] OwnFiles = { Product.ExeName, Product.UninstallerName, "LICENSE.txt", "README.txt" };
        private static readonly string[] OwnFolders = { "data" };

        private readonly Action<string> log;
        private readonly Action<int> progress;

        public Installer(Action<string> log, Action<int> progress)
        {
            this.log = log;
            this.progress = progress;
            DeferredDeletes = new List<string>();
        }

        /// <summary>Files that were in use during uninstall; removed after setup exits.</summary>
        public List<string> DeferredDeletes { get; private set; }

        /// <summary>Install folder to remove (if empty) after setup exits.</summary>
        public string DeferredFolder { get; private set; }

        // =====================================================================
        // Install
        // =====================================================================

        public void Install(InstallOptions o)
        {
            string dir = Path.GetFullPath(o.InstallDir).TrimEnd('\\');
            string exe = Path.Combine(dir, Product.ExeName);
            string uninstaller = Path.Combine(dir, Product.UninstallerName);
            RegistryKey root = Root(o.Scope);

            if (o.Existing != null)
                Say("Updating " + Product.Name + " from version " + (o.Existing.Version ?? "?") + " to " + Product.Version);
            else
                Say("Installing " + Product.Name + " " + Product.Version);

            Step(5, "Creating folder: " + dir);
            Directory.CreateDirectory(dir);

            // Old game data goes first so that files removed in this version do not linger.
            foreach (string folder in OwnFolders)
            {
                string path = Path.Combine(dir, folder);
                if (Directory.Exists(path))
                {
                    Step(10, "Removing old " + folder + " folder");
                    Retry(() => Directory.Delete(path, true));
                }
            }

            Step(15, "Copying the game files");
            long bytes = 0;
            using (Stream s = OpenPayload(PayloadName))
            {
                if (s == null) throw new InvalidOperationException("Setup is damaged: the game files are missing.");
                using (var zip = new ZipArchive(s, ZipArchiveMode.Read))
                {
                    int total = zip.Entries.Count, done = 0;
                    foreach (ZipArchiveEntry entry in zip.Entries)
                    {
                        done++;
                        string rel = entry.FullName.Replace('/', '\\');
                        string target = Path.GetFullPath(Path.Combine(dir, rel));
                        if (!target.StartsWith(dir + "\\", StringComparison.OrdinalIgnoreCase))
                            throw new InvalidOperationException("Setup is damaged: bad file name " + entry.FullName);
                        if (rel.EndsWith("\\")) { Directory.CreateDirectory(target); continue; }
                        Directory.CreateDirectory(Path.GetDirectoryName(target));
                        ZipArchiveEntry e = entry;
                        Retry(() =>
                        {
                            using (Stream src = e.Open())
                            using (var f = new FileStream(target, FileMode.Create, FileAccess.Write, FileShare.None))
                                src.CopyTo(f);
                        });
                        bytes += entry.Length;
                        if (progress != null) progress(15 + 45 * done / Math.Max(1, total));
                    }
                }
            }
            if (!File.Exists(exe)) throw new InvalidOperationException("Setup is damaged: " + Product.ExeName + " is missing.");

            Step(65, "Creating " + Product.UninstallerName);
            if (!SamePath(Program.SelfPath, uninstaller))
                Retry(() => File.Copy(Program.SelfPath, uninstaller, true));
            bytes += new FileInfo(uninstaller).Length;

            Step(75, "Registering in Apps & features");
            using (RegistryKey k = root.CreateSubKey(UninstallKey))
            {
                k.SetValue("DisplayName", Product.Name);
                k.SetValue("DisplayVersion", Product.Version);
                k.SetValue("Publisher", Product.Publisher);
                k.SetValue("DisplayIcon", exe + ",0");
                k.SetValue("InstallLocation", dir);
                k.SetValue("UninstallString", "\"" + uninstaller + "\"");
                k.SetValue("QuietUninstallString", "\"" + uninstaller + "\" /S");
                k.SetValue("NoModify", 1, RegistryValueKind.DWord);
                k.SetValue("NoRepair", 1, RegistryValueKind.DWord);
                k.SetValue("EstimatedSize", (int)Math.Max(1, bytes / 1024), RegistryValueKind.DWord);
                k.SetValue("InstallDate", DateTime.Now.ToString("yyyyMMdd"));
                k.SetValue("URLInfoAbout", "https://github.com/User-beta/DrawIt-RaceIt");
            }

            Step(82, "Registering the game name");
            using (RegistryKey k = root.CreateSubKey(AppPathsKey))
            {
                k.SetValue("", exe);
                k.SetValue("Path", dir);
            }

            Step(90, "Creating shortcuts");
            string startLnk = StartMenuShortcut(o.Scope);
            string deskLnk = DesktopShortcut(o.Scope);
            if (o.StartMenu) ShellLink.Create(startLnk, exe, dir, Product.Description);
            else DeleteFile(startLnk);
            if (o.Desktop) ShellLink.Create(deskLnk, exe, dir, Product.Description);
            else DeleteFile(deskLnk);

            Step(100, "Installation complete.");
        }

        /// <summary>Unpacked size of the game files, for the "space needed" line.</summary>
        public static long PayloadSize()
        {
            long bytes = 0;
            using (Stream s = OpenPayload(PayloadName))
            {
                if (s == null) return 0;
                using (var zip = new ZipArchive(s, ZipArchiveMode.Read))
                    foreach (ZipArchiveEntry e in zip.Entries) bytes += e.Length;
            }
            return bytes;
        }

        // =====================================================================
        // Uninstall
        // =====================================================================

        public void Uninstall(string dir, InstallScope scope, bool purgeUserData)
        {
            dir = Path.GetFullPath(dir).TrimEnd('\\');
            RegistryKey root = Root(scope);

            Step(20, "Removing shortcuts");
            DeleteFile(StartMenuShortcut(scope));
            DeleteFile(DesktopShortcut(scope));

            Step(40, "Removing the game name");
            DeleteTree(root, AppPathsKey);

            Step(60, "Removing files");
            // Only our own files are deleted; anything else in the folder is left alone.
            // A file that is still in use (Uninstall.exe while it waits for us) is deleted right after we exit.
            foreach (string folder in OwnFolders)
            {
                string path = Path.Combine(dir, folder);
                if (!Directory.Exists(path)) continue;
                try { Retry(() => Directory.Delete(path, true)); }
                catch (Exception ex) { Say("Could not remove " + path + " (" + ex.Message + ")"); }
            }
            foreach (string name in OwnFiles)
            {
                string path = Path.Combine(dir, name);
                if (!File.Exists(path)) continue;
                try
                {
                    Retry(() => File.Delete(path));
                }
                catch (Exception)
                {
                    DeferredDeletes.Add(path);
                    Say("Will remove " + name + " after Uninstall closes.");
                }
            }
            DeferredFolder = dir;
            try
            {
                if (Directory.Exists(dir) && Directory.GetFileSystemEntries(dir).Length == 0) Directory.Delete(dir);
                else if (Directory.Exists(dir) && DeferredDeletes.Count == 0)
                    Say("Left the folder in place because it has other files in it: " + dir);
            }
            catch (Exception ex)
            {
                Say("Could not remove the folder " + dir + " (" + ex.Message + ")");
            }

            if (purgeUserData)
            {
                Step(80, "Removing settings and saved tracks");
                try
                {
                    if (Directory.Exists(Product.UserDataDir)) Directory.Delete(Product.UserDataDir, true);
                    string nworks = Path.GetDirectoryName(Product.UserDataDir);
                    if (Directory.Exists(nworks) && Directory.GetFileSystemEntries(nworks).Length == 0) Directory.Delete(nworks);
                }
                catch (Exception ex)
                {
                    Say("Could not remove the settings (" + ex.Message + ")");
                }
            }

            Step(90, "Removing from Apps & features");
            DeleteTree(root, UninstallKey);

            Step(100, "Uninstall complete.");
        }

        // =====================================================================
        // Lookup
        // =====================================================================

        public static ExistingInstall FindExisting(bool? allUsers = null)
        {
            InstallScope[] scopes = !allUsers.HasValue
                ? new[] { InstallScope.CurrentUser, InstallScope.AllUsers }
                : new[] { allUsers.Value ? InstallScope.AllUsers : InstallScope.CurrentUser };
            foreach (InstallScope scope in scopes)
            {
                using (RegistryKey k = Root(scope).OpenSubKey(UninstallKey))
                {
                    if (k == null) continue;
                    string dir = k.GetValue("InstallLocation") as string;
                    if (string.IsNullOrEmpty(dir)) continue;
                    return new ExistingInstall
                    {
                        Scope = scope,
                        Dir = dir,
                        Version = k.GetValue("DisplayVersion") as string,
                        HasStartMenu = File.Exists(StartMenuShortcut(scope)),
                        HasDesktop = File.Exists(DesktopShortcut(scope))
                    };
                }
            }
            return null;
        }

        /// <summary>Compares "1.2.3" style versions. A missing or unreadable version counts as oldest.</summary>
        public static int CompareVersions(string a, string b)
        {
            Version va, vb;
            bool okA = System.Version.TryParse(a ?? "", out va);
            bool okB = System.Version.TryParse(b ?? "", out vb);
            if (!okA && !okB) return 0;
            if (!okA) return -1;
            if (!okB) return 1;
            return va.CompareTo(vb);
        }

        public static InstallScope DetectScope(string dir)
        {
            foreach (InstallScope scope in new[] { InstallScope.AllUsers, InstallScope.CurrentUser })
            {
                using (RegistryKey k = Root(scope).OpenSubKey(UninstallKey))
                {
                    if (k != null && SamePath(k.GetValue("InstallLocation") as string, dir)) return scope;
                }
            }
            string programFiles = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
            return dir.StartsWith(programFiles, StringComparison.OrdinalIgnoreCase) ? InstallScope.AllUsers : InstallScope.CurrentUser;
        }

        /// <summary>Asks running copies of the game (from the install folder) to close. Returns false if they stay open.</summary>
        public static bool CloseRunningApp(string dir, bool silent, IWin32Window owner)
        {
            for (int round = 0; ; round++)
            {
                List<Process> running = FindRunning(dir);
                if (running.Count == 0) return true;

                if (!silent && round == 0)
                {
                    DialogResult r = MessageBox.Show(owner,
                        Product.Name + " is running and will be closed.\n\nYour settings are saved when it closes. Click OK to continue.",
                        Product.Name + " Setup", MessageBoxButtons.OKCancel, MessageBoxIcon.Information);
                    if (r != DialogResult.OK) return false;
                }

                foreach (Process p in running)
                {
                    try { p.CloseMainWindow(); }
                    catch (Exception) { }
                }
                foreach (Process p in running)
                {
                    try { p.WaitForExit(silent ? 5000 : 10000); }
                    catch (Exception) { }
                }

                running = FindRunning(dir);
                if (running.Count == 0) return true;

                if (silent)
                {
                    foreach (Process p in running)
                    {
                        try { p.Kill(); p.WaitForExit(5000); }
                        catch (Exception) { }
                    }
                    return FindRunning(dir).Count == 0;
                }

                DialogResult retry = MessageBox.Show(owner,
                    Product.Name + " is still open.\n\nClose it, then click Retry.",
                    Product.Name + " Setup", MessageBoxButtons.RetryCancel, MessageBoxIcon.Warning);
                if (retry != DialogResult.Retry) return false;
            }
        }

        private static List<Process> FindRunning(string dir)
        {
            var list = new List<Process>();
            string target = Path.Combine(dir, Product.ExeName);
            foreach (Process p in Process.GetProcessesByName(Path.GetFileNameWithoutExtension(Product.ExeName)))
            {
                try
                {
                    if (SamePath(p.MainModule.FileName, target)) list.Add(p);
                }
                catch (Exception) { } // another user's process: not ours to close
            }
            return list;
        }

        public static string StartMenuShortcut(InstallScope scope)
        {
            var folder = scope == InstallScope.AllUsers ? Environment.SpecialFolder.CommonPrograms : Environment.SpecialFolder.Programs;
            return Path.Combine(Environment.GetFolderPath(folder), Product.Name + ".lnk");
        }

        public static string DesktopShortcut(InstallScope scope)
        {
            var folder = scope == InstallScope.AllUsers ? Environment.SpecialFolder.CommonDesktopDirectory : Environment.SpecialFolder.DesktopDirectory;
            return Path.Combine(Environment.GetFolderPath(folder), Product.Name + ".lnk");
        }

        // =====================================================================
        // Helpers
        // =====================================================================

        private static RegistryKey Root(InstallScope scope)
        {
            return scope == InstallScope.AllUsers ? Registry.LocalMachine : Registry.CurrentUser;
        }

        private void Step(int percent, string message)
        {
            Say(message);
            if (progress != null) progress(percent);
        }

        private void Say(string message)
        {
            if (log != null) log(message);
        }

        public static Stream OpenPayload(string name)
        {
            return Assembly.GetExecutingAssembly().GetManifestResourceStream("DrawItSetup.Payload." + name);
        }

        /// <summary>Retries file operations a few times, for files that are briefly locked.</summary>
        private static void Retry(Action action)
        {
            for (int attempt = 1; ; attempt++)
            {
                try
                {
                    action();
                    return;
                }
                catch (IOException)
                {
                    if (attempt >= 10) throw;
                }
                catch (UnauthorizedAccessException)
                {
                    if (attempt >= 6) throw; // also what Windows reports for a running .exe
                }
                Thread.Sleep(500);
            }
        }

        private static bool SamePath(string a, string b)
        {
            if (string.IsNullOrEmpty(a) || string.IsNullOrEmpty(b)) return false;
            try
            {
                return string.Equals(Path.GetFullPath(a).TrimEnd('\\'), Path.GetFullPath(b).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase);
            }
            catch (Exception)
            {
                return false;
            }
        }

        private static void DeleteTree(RegistryKey root, string path)
        {
            try { root.DeleteSubKeyTree(path, false); }
            catch (Exception) { }
        }

        private void DeleteFile(string path)
        {
            try
            {
                if (File.Exists(path)) File.Delete(path);
            }
            catch (Exception ex)
            {
                Say("Could not delete " + path + " (" + ex.Message + ")");
            }
        }
    }
}
