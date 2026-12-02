using System;
using System.Diagnostics;
using System.IO;
using System.Windows.Forms;
internal static class QtNetworkLauncher {
    [STAThread]
    private static void Main() {
        try {
            string root = AppDomain.CurrentDomain.BaseDirectory;
            string script = Path.Combine(root, "Start-V4-Network-Qt.ps1");
            if (!File.Exists(script)) throw new FileNotFoundException("Wallet network launcher is missing.", script);
            string powershell = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), "System32", "WindowsPowerShell", "v1.0", "powershell.exe");
            var info = new ProcessStartInfo(powershell, "-NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"" + script + "\"");
            info.WorkingDirectory = root;
            info.UseShellExecute = false;
            info.CreateNoWindow = true;
            info.RedirectStandardError = true;
            using (var p = Process.Start(info)) {
                string error = p.StandardError.ReadToEnd();
                p.WaitForExit();
                if (p.ExitCode != 0) MessageBox.Show(error, "BTCN2 Qt network startup", MessageBoxButtons.OK, MessageBoxIcon.Error);
            }
        } catch (Exception e) { MessageBox.Show(e.Message, "BTCN2 Qt Wallet", MessageBoxButtons.OK, MessageBoxIcon.Error); }
    }
}
