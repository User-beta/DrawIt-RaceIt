using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Security.Principal;
using System.Windows.Forms;

[assembly: AssemblyTitle("DrawIt-RaceIt Setup")]
[assembly: AssemblyDescription("DrawIt-RaceIt Setup")]
[assembly: AssemblyCompany("NWorks")]
[assembly: AssemblyProduct("DrawIt-RaceIt")]
[assembly: AssemblyCopyright("Copyright (c) 2026 NWorks. All rights reserved.")]

namespace DrawItSetup
{
    internal static class Product
    {
        public const string Name = "DrawIt-RaceIt";
        public const string Version = BuildInfo.Version;
        public const string Publisher = "NWorks";
        public const string ExeName = "DrawIt-RaceIt.exe";
        public const string UninstallerName = "Uninstall.exe";
        public const string UninstallKeyName = "NWorks.DrawItRaceIt";
        public const string Description = "Draw your own race tracks and race them";
        /// <summary>Folder with settings and saves (kept on uninstall unless the player asks).</summary>
        public static string UserDataDir
        {
            get { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData), "NWorks", Name); }
        }
    }

    /// <summary>Command-line switches. Run "Setup.exe /?" to see them.</summary>
    internal sealed class SetupArgs
    {
        public bool Silent;
        public bool Uninstall;
        public bool InstallUi;   // internal: elevated copy that goes straight to installing
        public bool TempCopy;    // internal: uninstaller running from %TEMP%
        public bool NoLaunch;
        public bool Launch;      // silent mode: start the game afterwards (used by the in-game updater)
        public bool Purge;       // uninstall: also delete settings and saves
        public int WaitPid;      // wait for this process to exit first (used by the in-game updater)
        public string LaunchArgs = "";  // /ARGS="...": command line for the game started by /LAUNCH
        public bool? AllUsers;
        public bool? StartMenu;
        public bool? Desktop;
        public string Dir;

        public static SetupArgs Parse(IEnumerable<string> args)
        {
            var a = new SetupArgs();
            foreach (string raw in args)
            {
                string s = raw.Trim();
                string u = s.ToUpperInvariant();
                if (u == "/S" || u == "/SILENT" || u == "/QUIET") a.Silent = true;
                else if (u == "/UNINSTALL") a.Uninstall = true;
                else if (u == "/INSTALLUI") a.InstallUi = true;
                else if (u == "/_TEMPCOPY") a.TempCopy = true;
                else if (u == "/ALLUSERS") a.AllUsers = true;
                else if (u == "/CURRENTUSER") a.AllUsers = false;
                else if (u == "/STARTMENU") a.StartMenu = true;
                else if (u == "/NOSTARTMENU") a.StartMenu = false;
                else if (u == "/DESKTOP") a.Desktop = true;
                else if (u == "/NODESKTOP") a.Desktop = false;
                else if (u == "/NOLAUNCH") a.NoLaunch = true;
                else if (u == "/LAUNCH") a.Launch = true;
                else if (u == "/PURGE") a.Purge = true;
                else if (u.StartsWith("/WAIT="))
                {
                    int pid;
                    if (int.TryParse(s.Substring(6), out pid)) a.WaitPid = pid;
                }
                else if (u.StartsWith("/D=")) a.Dir = s.Substring(3).Trim().Trim('"');
                else if (u.StartsWith("/ARGS=")) a.LaunchArgs = s.Substring(6).Trim();
            }
            return a;
        }
    }

    internal static class Program
    {
        private const string HelpText =
            "DrawIt-RaceIt Setup\n\n" +
            "Setup.exe [options]\n\n" +
            "/S\tSilent install (no windows)\n" +
            "/CURRENTUSER\tInstall only for you, no admin rights needed (default)\n" +
            "/ALLUSERS\tInstall for everyone, in Program Files\n" +
            "/D=folder\tInstall folder\n" +
            "/NOSTARTMENU\tNo Start menu shortcut\n" +
            "/NODESKTOP\tNo desktop shortcut\n" +
            "/NOLAUNCH\tDon't start the game afterwards\n" +
            "/LAUNCH\tWith /S: start the game afterwards\n" +
            "/WAIT=pid\tWait for that process to close first\n\n" +
            "Uninstall.exe [/S] [/PURGE]\tRemove the game (silently with /S; /PURGE also deletes settings and saves)";

        public static bool IsAdmin
        {
            get
            {
                using (WindowsIdentity id = WindowsIdentity.GetCurrent())
                    return new WindowsPrincipal(id).IsInRole(WindowsBuiltInRole.Administrator);
            }
        }

        public static string SelfPath
        {
            get { return Application.ExecutablePath; }
        }

        [STAThread]
        private static int Main(string[] args)
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);

            if (args.Any(x => x == "/?" || x.Equals("/HELP", StringComparison.OrdinalIgnoreCase)))
            {
                MessageBox.Show(HelpText, Product.Name + " Setup", MessageBoxButtons.OK, MessageBoxIcon.Information);
                return 0;
            }

            SetupArgs a = SetupArgs.Parse(args);
            bool uninstall = a.Uninstall
                || Path.GetFileName(SelfPath).Equals(Product.UninstallerName, StringComparison.OrdinalIgnoreCase);
            try
            {
                return uninstall ? UninstallFlow.Run(a) : InstallFlow.Run(a, args);
            }
            catch (Exception ex)
            {
                Log.Write("Unexpected error: " + ex);
                if (!a.Silent)
                    MessageBox.Show("Something went wrong:\n\n" + ex.Message, Product.Name + " Setup",
                        MessageBoxButtons.OK, MessageBoxIcon.Error);
                return 1;
            }
        }

        public static string Quote(string s)
        {
            return s.IndexOfAny(new[] { ' ', '\t' }) >= 0 ? "\"" + s + "\"" : s;
        }

        public static string JoinArgs(IEnumerable<string> args)
        {
            return string.Join(" ", args.Select(Quote));
        }

        /// <summary>Starts a copy of a program with admin rights. Throws Win32Exception if the user says no.</summary>
        public static Process StartElevated(string exe, string args)
        {
            return Process.Start(new ProcessStartInfo(exe, args) { UseShellExecute = true, Verb = "runas" });
        }

        public static int ExitCodeOf(Process p)
        {
            try { return p.ExitCode; }
            catch (Exception) { return 0; }
        }

        /// <summary>Starts the installed game as the normal user.</summary>
        public static void LaunchGame(string dir) { LaunchGame(dir, ""); }

        public static void LaunchGame(string dir, string args)
        {
            string exe = Path.Combine(dir, Product.ExeName);
            try
            {
                if (IsAdmin)
                    Process.Start(new ProcessStartInfo("explorer.exe", "\"" + exe + "\"") { UseShellExecute = false });
                else
                    Process.Start(new ProcessStartInfo(exe, args ?? "") { UseShellExecute = true, WorkingDirectory = dir });
            }
            catch (Exception ex)
            {
                Log.Write("Could not start the game: " + ex.Message);
            }
        }
    }

    internal static class InstallFlow
    {
        public static int Run(SetupArgs a, string[] rawArgs)
        {
            if (a.WaitPid > 0)
            {
                try
                {
                    Process p = Process.GetProcessById(a.WaitPid);
                    Log.Write("Waiting for process " + a.WaitPid + " to close");
                    p.WaitForExit(30000);
                }
                catch (Exception) { } // already gone
            }

            InstallOptions o = InstallOptions.Create(a);

            if (!a.Silent)
            {
                using (var form = new SetupForm(o, a.InstallUi))
                {
                    Application.Run(form);
                    return form.ExitCode;
                }
            }

            if (o.Scope == InstallScope.AllUsers && !Program.IsAdmin)
            {
                try
                {
                    Process p = Program.StartElevated(Program.SelfPath, Program.JoinArgs(rawArgs));
                    p.WaitForExit();
                    return Program.ExitCodeOf(p);
                }
                catch (Win32Exception)
                {
                    Log.Write("Administrator permission was refused.");
                    return 1;
                }
            }

            try
            {
                Log.Write("Silent install to " + o.InstallDir);
                if (!Installer.CloseRunningApp(o.InstallDir, true, null)) return 1;
                new Installer(Log.Write, null).Install(o);
                Log.Write("Install finished.");
                if (a.Launch) Program.LaunchGame(o.InstallDir, a.LaunchArgs);
                return 0;
            }
            catch (Exception ex)
            {
                Log.Write("Install failed: " + ex);
                return 1;
            }
        }
    }

    internal static class UninstallFlow
    {
        private const string Title = Product.Name + " Uninstall";

        public static int Run(SetupArgs a)
        {
            return a.TempCopy ? RunFromTemp(a) : HandOffToTemp(a);
        }

        /// <summary>
        /// Stage 1: Uninstall.exe can't delete itself or its folder while running, so it copies
        /// itself to %TEMP% and lets that copy do the work (with admin rights if needed).
        /// </summary>
        private static int HandOffToTemp(SetupArgs a)
        {
            string dir = !string.IsNullOrEmpty(a.Dir) ? a.Dir : Path.GetDirectoryName(Program.SelfPath);
            dir = Path.GetFullPath(dir).TrimEnd('\\');
            InstallScope scope = a.AllUsers.HasValue
                ? (a.AllUsers.Value ? InstallScope.AllUsers : InstallScope.CurrentUser)
                : Installer.DetectScope(dir);

            string temp = Path.Combine(Path.GetTempPath(),
                "DrawItRaceIt-Uninstall-" + Guid.NewGuid().ToString("N").Substring(0, 8) + ".exe");
            File.Copy(Program.SelfPath, temp, true);

            var args = new List<string> { "/UNINSTALL", "/_TEMPCOPY", scope == InstallScope.AllUsers ? "/ALLUSERS" : "/CURRENTUSER", "/D=" + dir };
            if (a.Silent) args.Add("/S");
            if (a.Purge) args.Add("/PURGE");

            var psi = new ProcessStartInfo(temp, Program.JoinArgs(args)) { UseShellExecute = true };
            if (scope == InstallScope.AllUsers && !Program.IsAdmin) psi.Verb = "runas";
            try
            {
                Process p = Process.Start(psi);
                if (!a.Silent || p == null) return 0;
                p.WaitForExit();
                return Program.ExitCodeOf(p);
            }
            catch (Win32Exception)
            {
                TryDelete(temp);
                if (!a.Silent)
                    MessageBox.Show("Administrator permission is needed to remove " + Product.Name + ".", Title,
                        MessageBoxButtons.OK, MessageBoxIcon.Warning);
                return 1;
            }
        }

        /// <summary>Stage 2: the copy in %TEMP% removes everything, then deletes itself.</summary>
        private static int RunFromTemp(SetupArgs a)
        {
            int code = 0;
            Installer installer = null;
            try
            {
                if (string.IsNullOrEmpty(a.Dir)) throw new InvalidOperationException("The install folder is missing.");
                string dir = Path.GetFullPath(a.Dir).TrimEnd('\\');
                InstallScope scope = a.AllUsers.HasValue
                    ? (a.AllUsers.Value ? InstallScope.AllUsers : InstallScope.CurrentUser)
                    : Installer.DetectScope(dir);

                bool purge = a.Purge;
                if (!a.Silent)
                {
                    DialogResult r = MessageBox.Show(
                        "Do you want to remove " + Product.Name + " from your computer?\n\n" + dir,
                        Title, MessageBoxButtons.YesNo, MessageBoxIcon.Question);
                    if (r != DialogResult.Yes) return 0;
                    if (Directory.Exists(Product.UserDataDir))
                    {
                        DialogResult keep = MessageBox.Show(
                            "Also delete your settings and saved tracks?\n\n" + Product.UserDataDir
                            + "\n\nChoose No to keep them for when you install the game again.",
                            Title, MessageBoxButtons.YesNo, MessageBoxIcon.Question, MessageBoxDefaultButton.Button2);
                        purge = keep == DialogResult.Yes;
                    }
                }

                if (!Installer.CloseRunningApp(dir, a.Silent, null)) return 1;

                Log.Write("Uninstalling from " + dir);
                installer = new Installer(Log.Write, null);
                installer.Uninstall(dir, scope, purge);
                Log.Write("Uninstall finished.");

                if (!a.Silent)
                    MessageBox.Show(Product.Name + " was removed from your computer.", Title,
                        MessageBoxButtons.OK, MessageBoxIcon.Information);
            }
            catch (Exception ex)
            {
                code = 1;
                Log.Write("Uninstall failed: " + ex);
                if (!a.Silent)
                    MessageBox.Show("Uninstall could not finish:\n\n" + ex.Message, Title,
                        MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
            finally
            {
                if (installer != null) ScheduleCleanup(installer.DeferredDeletes, installer.DeferredFolder);
                else ScheduleCleanup(new List<string>(), null);
            }
            return code;
        }

        /// <summary>
        /// After this process exits, deletes the temporary uninstaller, any files that were still
        /// in use, and the install folder if it is then empty (rmdir without /s never deletes other files).
        /// </summary>
        private static void ScheduleCleanup(List<string> files, string folder)
        {
            try
            {
                var del = new List<string> { Program.SelfPath };
                del.AddRange(files);
                string deletes = string.Join(" & ", del.Select(f => "del /f /q \"" + f + "\" 2>nul"));
                string cmd = "/c ping 127.0.0.1 -n 3 > nul & " + deletes
                           + " & ping 127.0.0.1 -n 3 > nul & " + deletes;
                if (!string.IsNullOrEmpty(folder)) cmd += " & rmdir \"" + folder + "\" 2>nul";
                Process.Start(new ProcessStartInfo("cmd.exe", cmd)
                {
                    CreateNoWindow = true,
                    UseShellExecute = false,
                    WindowStyle = ProcessWindowStyle.Hidden
                });
            }
            catch (Exception) { }
        }

        private static void TryDelete(string path)
        {
            try { File.Delete(path); }
            catch (Exception) { }
        }
    }

    internal static class Log
    {
        private static readonly string LogFile = Path.Combine(Path.GetTempPath(), "DrawItRaceIt-Setup.log");

        public static void Write(string message)
        {
            try
            {
                File.AppendAllText(LogFile, DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss") + "  " + message + Environment.NewLine);
            }
            catch (Exception) { }
        }
    }
}
