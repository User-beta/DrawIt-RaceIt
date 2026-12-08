using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;
using System.Windows.Forms;

namespace DrawItSetup
{
    /// <summary>The setup wizard: Welcome, Options, Installing, Finished.</summary>
    internal sealed class SetupForm : Form
    {
        private const int PageWelcome = 0;
        private const int PageOptions = 1;
        private const int PageProgress = 2;
        private const int PageFinish = 3;
        private const int ContentWidth = 412;

        // The game's "Night Track" colours.
        private static readonly Color BannerTop = Color.FromArgb(11, 16, 32);
        private static readonly Color BannerBottom = Color.FromArgb(26, 37, 64);
        private static readonly Color Lime = Color.FromArgb(182, 242, 58);
        private static readonly Color Muted = Color.FromArgb(96, 96, 96);

        private readonly InstallOptions options;
        private readonly bool autoInstall;
        private readonly Panel[] pages = new Panel[4];
        private int page;

        private Button btnBack;
        private Button btnNext;
        private Button btnCancel;
        private RadioButton rbAllUsers;
        private RadioButton rbCurrentUser;
        private TextBox txtDir;
        private Button btnBrowse;
        private CheckBox chkStartMenu;
        private CheckBox chkDesktop;
        private CheckBox chkLaunch;
        private Label lblStatus;
        private ProgressBar progressBar;
        private TextBox txtLog;
        private Label lblFinishTitle;
        private Label lblFinishText;

        private bool initializing = true;
        private bool dirEdited;
        private bool installing;
        private bool succeeded;
        private bool closeConfirmed;

        public int ExitCode { get; private set; }

        public SetupForm(InstallOptions options, bool autoInstall)
        {
            this.options = options;
            this.autoInstall = autoInstall;
            ExitCode = 1;

            // Sizes below are for 96 DPI (100%). Build everything, then scale it all to the screen
            // in one pass when layout resumes (setting the scale mode first would scale nothing).
            SuspendLayout();
            Text = Product.Name + " Setup";
            Font = new Font("Segoe UI", 9f);
            FormBorderStyle = FormBorderStyle.FixedDialog;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            ClientSize = new Size(640, 430);
            BackColor = Color.White;
            try { Icon = Icon.ExtractAssociatedIcon(Program.SelfPath); }
            catch (Exception) { }

            var content = new Panel { Dock = DockStyle.Fill, Padding = new Padding(24, 20, 24, 8) };
            Controls.Add(content);
            Controls.Add(BuildBanner());
            Controls.Add(BuildButtonBar());

            pages[PageWelcome] = BuildWelcomePage();
            pages[PageOptions] = BuildOptionsPage();
            pages[PageProgress] = BuildProgressPage();
            pages[PageFinish] = BuildFinishPage();
            foreach (Panel p in pages) content.Controls.Add(p);

            AutoScaleDimensions = new SizeF(96f, 96f);
            AutoScaleMode = AutoScaleMode.Dpi;
            ResumeLayout(false);
            PerformLayout();

            initializing = false;
            ShowPage(autoInstall ? PageProgress : PageWelcome);
        }

        // =====================================================================
        // Layout
        // =====================================================================

        private Control BuildBanner()
        {
            var banner = new Panel { Dock = DockStyle.Left, Width = 180 };
            banner.Paint += (s, e) =>
            {
                using (var b = new LinearGradientBrush(banner.ClientRectangle, BannerTop, BannerBottom, LinearGradientMode.Vertical))
                    e.Graphics.FillRectangle(b, banner.ClientRectangle);
            };
            var pic = new PictureBox
            {
                Size = new Size(64, 64),
                Location = new Point(58, 48),
                SizeMode = PictureBoxSizeMode.Zoom,
                BackColor = Color.Transparent
            };
            using (Stream s = Installer.OpenPayload("Banner.png"))
            {
                if (s != null)
                    using (Image img = Image.FromStream(s)) pic.Image = new Bitmap(img);
            }
            var name = new Label
            {
                Text = "DRAW IT.",
                ForeColor = Color.White,
                Font = new Font("Bahnschrift SemiBold", 15f),
                TextAlign = ContentAlignment.BottomCenter,
                Location = new Point(0, 124),
                Size = new Size(180, 30),
                BackColor = Color.Transparent
            };
            var name2 = new Label
            {
                Text = "RACE IT.",
                ForeColor = Lime,
                Font = new Font("Bahnschrift SemiBold", 15f),
                TextAlign = ContentAlignment.TopCenter,
                Location = new Point(0, 154),
                Size = new Size(180, 30),
                BackColor = Color.Transparent
            };
            banner.Controls.Add(name2);
            var version = new Label
            {
                Text = "Version " + Product.Version,
                ForeColor = Color.FromArgb(169, 180, 204),
                TextAlign = ContentAlignment.MiddleCenter,
                Location = new Point(0, 186),
                Size = new Size(180, 20),
                BackColor = Color.Transparent
            };
            banner.Controls.Add(pic);
            banner.Controls.Add(name);
            banner.Controls.Add(version);
            return banner;
        }

        private Control BuildButtonBar()
        {
            var bar = new Panel { Dock = DockStyle.Bottom, Height = 54, BackColor = Color.FromArgb(243, 243, 243) };
            bar.Controls.Add(new Panel { Dock = DockStyle.Top, Height = 1, BackColor = Color.FromArgb(222, 222, 222) });

            int cancelX = 640 - 16 - 88;
            int nextX = cancelX - 12 - 88;
            int backX = nextX - 6 - 88;
            btnBack = new Button { Text = "< Back", Size = new Size(88, 28), Location = new Point(backX, 13), FlatStyle = FlatStyle.System };
            btnNext = new Button { Text = "Next >", Size = new Size(88, 28), Location = new Point(nextX, 13), FlatStyle = FlatStyle.System };
            btnCancel = new Button { Text = "Cancel", Size = new Size(88, 28), Location = new Point(cancelX, 13), FlatStyle = FlatStyle.System };
            btnBack.Click += delegate { ShowPage(PageWelcome); };
            btnNext.Click += delegate { OnNext(); };
            btnCancel.Click += delegate { Close(); };
            bar.Controls.Add(btnBack);
            bar.Controls.Add(btnNext);
            bar.Controls.Add(btnCancel);
            return bar;
        }

        private static Panel NewPage()
        {
            return new Panel { Dock = DockStyle.Fill, Visible = false };
        }

        private static Label AddTitle(Panel p, string text)
        {
            var l = new Label
            {
                Text = text,
                Font = new Font("Segoe UI Semibold", 13f),
                ForeColor = Color.FromArgb(32, 32, 32),
                AutoSize = true,
                MaximumSize = new Size(ContentWidth, 0),
                Location = new Point(0, 0)
            };
            p.Controls.Add(l);
            return l;
        }

        private static Label AddText(Panel p, string text, int x, int y, bool muted)
        {
            var l = new Label
            {
                Text = text,
                AutoSize = true,
                MaximumSize = new Size(ContentWidth - x, 0),
                Location = new Point(x, y)
            };
            if (muted)
            {
                l.ForeColor = Muted;
                l.Font = new Font("Segoe UI", 8.25f);
            }
            p.Controls.Add(l);
            return l;
        }

        private Panel BuildWelcomePage()
        {
            Panel p = NewPage();
            ExistingInstall ex = options.Existing;
            string title;
            string text;
            if (ex == null)
            {
                title = "Welcome to " + Product.Name + " Setup";
                text = "This will install " + Product.Name + " " + Product.Version + " on your computer.\n\n"
                     + Product.Name + " is a racing game: sketch a circuit with your mouse or finger, "
                     + "shape it, and race it. It also comes with real-world circuits to drive.\n\n"
                     + "It needs Windows 10 or 11 and a graphics card with Direct3D 11 (almost every PC has one). "
                     + "Nothing else is downloaded or installed.";
            }
            else if (ex.CompareToSetup < 0)
            {
                title = "Update " + Product.Name;
                text = "Version " + (ex.Version ?? "?") + " is installed in:\n" + ex.Dir + "\n\n"
                     + "Setup will update it to version " + Product.Version + ". Your settings, saved tracks and shortcuts are kept.\n\n"
                     + "What's new:\n" + BuildInfo.WhatsNew;
            }
            else if (ex.CompareToSetup == 0)
            {
                title = "Reinstall " + Product.Name;
                text = "Version " + Product.Version + " is already installed in:\n" + ex.Dir + "\n\n"
                     + "Setup will install it again, which can fix a damaged install. Your settings are kept.";
            }
            else
            {
                title = "A newer version is installed";
                text = "Version " + ex.Version + " is installed in:\n" + ex.Dir + "\n\n"
                     + "This Setup has the older version " + Product.Version + ". Continue only if you want to go back to it.";
            }
            if (ex != null) text += "\n\nIf " + Product.Name + " is open, Setup will ask to close it.";
            text += "\n\nClick Next to continue.";
            AddTitle(p, title);
            AddText(p, text, 0, 48, false);
            return p;
        }

        private bool IsUpdate
        {
            get { return options.Existing != null && options.Existing.CompareToSetup < 0; }
        }

        private Panel BuildOptionsPage()
        {
            Panel p = NewPage();
            AddTitle(p, options.Existing != null ? "Check the options" : "Choose install options");

            AddText(p, "Install for:", 0, 44, false).Font = new Font("Segoe UI Semibold", 9f);
            rbCurrentUser = new RadioButton { Text = "Only me (recommended)", AutoSize = true, Location = new Point(0, 66) };
            AddText(p, "Installs to your user folder. No administrator permission needed.", 18, 88, true);
            rbAllUsers = new RadioButton { Text = "Everyone on this computer", AutoSize = true, Location = new Point(0, 120) };
            AddText(p, "Installs to Program Files. Needs administrator permission.", 18, 142, true);
            p.Controls.Add(rbCurrentUser);
            p.Controls.Add(rbAllUsers);

            AddText(p, "Install folder:", 0, 176, false).Font = new Font("Segoe UI Semibold", 9f);
            txtDir = new TextBox { Location = new Point(0, 197), Width = 316 };
            btnBrowse = new Button { Text = "Browse...", Location = new Point(324, 195), Size = new Size(88, 26), FlatStyle = FlatStyle.System };
            p.Controls.Add(txtDir);
            p.Controls.Add(btnBrowse);

            chkStartMenu = new CheckBox { Text = "Create a Start menu shortcut", AutoSize = true, Location = new Point(0, 238) };
            chkDesktop = new CheckBox { Text = "Create a desktop shortcut", AutoSize = true, Location = new Point(0, 262) };
            p.Controls.Add(chkStartMenu);
            p.Controls.Add(chkDesktop);
            AddText(p, "Space needed: about " + SpaceNeededMb() + " MB", 0, 296, true);

            // Initial values
            rbAllUsers.Checked = options.Scope == InstallScope.AllUsers;
            rbCurrentUser.Checked = options.Scope == InstallScope.CurrentUser;
            txtDir.Text = options.InstallDir;
            dirEdited = options.Existing != null
                || !string.Equals(options.InstallDir, InstallOptions.DefaultDir(options.Scope), StringComparison.OrdinalIgnoreCase);
            chkStartMenu.Checked = options.StartMenu;
            chkDesktop.Checked = options.Desktop;
            if (options.Existing != null)
            {
                // Updating in place: location and scope stay the same.
                rbAllUsers.Enabled = false;
                rbCurrentUser.Enabled = false;
                txtDir.ReadOnly = true;
                btnBrowse.Enabled = false;
            }

            rbAllUsers.CheckedChanged += delegate { OnScopeChanged(); };
            txtDir.TextChanged += delegate { if (!initializing) dirEdited = true; };
            btnBrowse.Click += delegate { BrowseForFolder(); };
            return p;
        }

        private Panel BuildProgressPage()
        {
            Panel p = NewPage();
            AddTitle(p, (IsUpdate ? "Updating " : "Installing ") + Product.Name);
            lblStatus = AddText(p, "Getting ready...", 0, 48, false);
            lblStatus.AutoSize = false;
            lblStatus.MaximumSize = Size.Empty;   // the wrap limit from AddText would collapse it to 0 px high
            lblStatus.Size = new Size(ContentWidth, 20);
            lblStatus.AutoEllipsis = true;
            progressBar = new ProgressBar { Location = new Point(0, 74), Size = new Size(ContentWidth, 18), Minimum = 0, Maximum = 100 };
            txtLog = new TextBox
            {
                Location = new Point(0, 106),
                Size = new Size(ContentWidth, 210),
                Multiline = true,
                ReadOnly = true,
                ScrollBars = ScrollBars.Vertical,
                BackColor = Color.White,
                Font = new Font("Segoe UI", 8.25f)
            };
            p.Controls.Add(progressBar);
            p.Controls.Add(txtLog);
            return p;
        }

        private Panel BuildFinishPage()
        {
            Panel p = NewPage();
            lblFinishTitle = AddTitle(p, "Setup complete");
            lblFinishText = AddText(p, "", 0, 48, false);
            chkLaunch = new CheckBox { Text = "Start " + Product.Name + " now", AutoSize = true, Location = new Point(0, 290), Checked = true };
            p.Controls.Add(chkLaunch);
            return p;
        }

        // =====================================================================
        // Navigation
        // =====================================================================

        private void ShowPage(int index)
        {
            page = index;
            for (int k = 0; k < pages.Length; k++) pages[k].Visible = k == index;
            btnBack.Visible = index == PageOptions;
            string installText = IsUpdate ? "Update"
                : options.Existing != null && options.Existing.CompareToSetup == 0 ? "Reinstall" : "Install";
            btnNext.Text = index == PageOptions ? installText : index == PageFinish ? "Finish" : "Next >";
            btnNext.Enabled = index != PageProgress;
            btnCancel.Visible = index != PageFinish;
            btnCancel.Enabled = index != PageProgress;
            AcceptButton = btnNext;
            UpdateShield();
        }

        private void OnNext()
        {
            switch (page)
            {
                case PageWelcome:
                    ShowPage(PageOptions);
                    break;
                case PageOptions:
                    StartInstall();
                    break;
                case PageFinish:
                    if (succeeded && chkLaunch.Visible && chkLaunch.Checked) LaunchApp();
                    closeConfirmed = true;
                    Close();
                    break;
            }
        }

        protected override void OnShown(EventArgs e)
        {
            base.OnShown(e);
            UpdateShield();
            if (autoInstall) StartInstall();
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            if (installing)
            {
                e.Cancel = true;
                return;
            }
            if (!closeConfirmed && page != PageFinish && e.CloseReason == CloseReason.UserClosing)
            {
                DialogResult r = MessageBox.Show(this, "Do you want to quit Setup?\n\n" + Product.Name + " will not be installed.",
                    Text, MessageBoxButtons.YesNo, MessageBoxIcon.Question);
                if (r != DialogResult.Yes)
                {
                    e.Cancel = true;
                    return;
                }
            }
            base.OnFormClosing(e);
        }

        private void OnScopeChanged()
        {
            if (initializing) return;
            if (!dirEdited)
            {
                initializing = true;
                txtDir.Text = InstallOptions.DefaultDir(rbAllUsers.Checked ? InstallScope.AllUsers : InstallScope.CurrentUser);
                initializing = false;
            }
            UpdateShield();
        }

        private void BrowseForFolder()
        {
            using (var dlg = new FolderBrowserDialog { Description = "Choose where to install " + Product.Name + ".", ShowNewFolderButton = true })
            {
                try
                {
                    string parent = Path.GetDirectoryName(txtDir.Text.Trim());
                    if (!string.IsNullOrEmpty(parent) && Directory.Exists(parent)) dlg.SelectedPath = parent;
                }
                catch (Exception) { }
                if (dlg.ShowDialog(this) != DialogResult.OK) return;
                string path = dlg.SelectedPath;
                if (!Path.GetFileName(path.TrimEnd('\\')).Equals(Product.Name, StringComparison.OrdinalIgnoreCase))
                    path = Path.Combine(path, Product.Name);
                txtDir.Text = path;
            }
        }

        // =====================================================================
        // Installing
        // =====================================================================

        private bool ReadOptions()
        {
            string dir = txtDir.Text.Trim().Trim('"');
            InstallScope scope = rbAllUsers.Checked ? InstallScope.AllUsers : InstallScope.CurrentUser;
            try
            {
                bool full = dir.Length > 0 && Path.IsPathRooted(dir) && (!dir.StartsWith("\\") || dir.StartsWith("\\\\"));
                if (!full)
                {
                    Warn("Please enter a full folder path, for example:\n" + InstallOptions.DefaultDir(scope));
                    return false;
                }
                dir = Path.GetFullPath(dir).TrimEnd('\\');
            }
            catch (Exception)
            {
                Warn("That folder path is not valid.");
                return false;
            }
            string driveRoot = (Path.GetPathRoot(dir) ?? "").TrimEnd('\\');
            if (dir.Equals(driveRoot, StringComparison.OrdinalIgnoreCase)) dir = Path.Combine(dir + "\\", Product.Name);

            if (scope == InstallScope.CurrentUser && options.Existing == null && IsProtectedFolder(dir))
            {
                Warn("\"Only me\" can't install into Program Files or Windows.\n\nChoose \"Everyone on this computer\", or pick a folder in your user profile.");
                return false;
            }

            options.InstallDir = dir;
            options.Scope = scope;
            options.StartMenu = chkStartMenu.Checked;
            options.Desktop = chkDesktop.Checked;
            return true;
        }

        private static bool IsProtectedFolder(string dir)
        {
            foreach (var f in new[] { Environment.SpecialFolder.ProgramFiles, Environment.SpecialFolder.ProgramFilesX86, Environment.SpecialFolder.Windows })
            {
                string root = Environment.GetFolderPath(f);
                if (!string.IsNullOrEmpty(root) && dir.StartsWith(root, StringComparison.OrdinalIgnoreCase)) return true;
            }
            return false;
        }

        private void StartInstall()
        {
            if (!ReadOptions()) return;

            if (options.Scope == InstallScope.AllUsers && !Program.IsAdmin)
            {
                RelaunchElevated();
                return;
            }
            if (!Installer.CloseRunningApp(options.InstallDir, false, this))
            {
                if (autoInstall) ShowPage(PageOptions);
                return;
            }

            ShowPage(PageProgress);
            installing = true;
            var worker = new Thread(DoInstall) { IsBackground = true, Name = "Install" };
            worker.Start();
        }

        /// <summary>Installing for everyone needs admin rights: start an elevated copy that continues from here.</summary>
        private void RelaunchElevated()
        {
            var args = new List<string>
            {
                "/INSTALLUI",
                "/ALLUSERS",
                "/D=" + options.InstallDir,
                options.StartMenu ? "/STARTMENU" : "/NOSTARTMENU",
                options.Desktop ? "/DESKTOP" : "/NODESKTOP"
            };
            try
            {
                Program.StartElevated(Program.SelfPath, Program.JoinArgs(args));
                ExitCode = 0;
                closeConfirmed = true;
                Close();
            }
            catch (Win32Exception)
            {
                Warn("Setup needs administrator permission to install for everyone.\n\nTo install without it, choose \"Only me\".");
            }
        }

        private void DoInstall()
        {
            Exception error = null;
            try
            {
                var installer = new Installer(
                    msg => OnUi(() => AddLog(msg)),
                    pct => OnUi(() => progressBar.Value = Math.Max(0, Math.Min(100, pct))));
                installer.Install(options);
            }
            catch (Exception ex)
            {
                error = ex;
                Log.Write("Install failed: " + ex);
            }
            OnUi(() => InstallDone(error));
        }

        private void OnUi(Action action)
        {
            if (IsHandleCreated && !IsDisposed) BeginInvoke(action);
        }

        private void AddLog(string message)
        {
            lblStatus.Text = message;
            txtLog.AppendText(message + Environment.NewLine);
        }

        private void InstallDone(Exception error)
        {
            installing = false;
            succeeded = error == null;
            ExitCode = succeeded ? 0 : 1;
            if (succeeded)
            {
                lblFinishTitle.Text = IsUpdate ? "Update complete" : "Setup complete";
                string text = IsUpdate
                    ? Product.Name + " was updated from version " + options.Existing.Version + " to " + Product.Version + " in:\n" + options.InstallDir
                    : Product.Name + " " + Product.Version + " is installed in:\n" + options.InstallDir;
                if (options.StartMenu || options.Desktop)
                    text += "\n\nStart it from the " + (options.StartMenu && options.Desktop ? "Start menu or the desktop."
                        : options.StartMenu ? "Start menu." : "desktop.");
                text += "\n\nYour settings and saved tracks are kept in your user folder, so they survive updates.";
                text += "\n\nTo remove the game later, go to Settings > Apps > Installed apps, or run Uninstall.exe in the install folder.";
                lblFinishText.Text = text;
                chkLaunch.Visible = true;
                chkLaunch.Checked = options.Launch;
            }
            else
            {
                lblFinishTitle.Text = "Setup failed";
                lblFinishText.Text = "Setup could not finish:\n\n" + error.Message + "\n\nYou can run Setup again. If it keeps failing, try a different folder.";
                chkLaunch.Visible = false;
            }
            ShowPage(PageFinish);
        }

        private void LaunchApp()
        {
            Program.LaunchGame(options.InstallDir);
        }

        // =====================================================================
        // Helpers
        // =====================================================================

        private void Warn(string message)
        {
            MessageBox.Show(this, message, Text, MessageBoxButtons.OK, MessageBoxIcon.Warning);
        }

        private static string SpaceNeededMb()
        {
            long bytes = Installer.PayloadSize();
            try { bytes += new FileInfo(Program.SelfPath).Length; }
            catch (Exception) { }
            return Math.Max(0.1, Math.Round(bytes / 1048576.0, 1)).ToString("0.0", System.Globalization.CultureInfo.CurrentCulture);
        }

        private const int BcmSetShield = 0x160C;

        [DllImport("user32.dll")]
        private static extern IntPtr SendMessage(IntPtr hWnd, int msg, IntPtr wParam, IntPtr lParam);

        /// <summary>Shows the Windows admin shield on the Install button when admin rights will be asked for.</summary>
        private void UpdateShield()
        {
            if (!btnNext.IsHandleCreated) return;
            bool show = page == PageOptions && rbAllUsers.Checked && !Program.IsAdmin;
            SendMessage(btnNext.Handle, BcmSetShield, IntPtr.Zero, new IntPtr(show ? 1 : 0));
        }
    }
}
