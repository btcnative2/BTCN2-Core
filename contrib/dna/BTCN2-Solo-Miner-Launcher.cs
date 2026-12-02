// Copyright (c) 2026 BTC Native2 contributors
// A windowless Windows launcher for the portable WPF mining dashboard.
using System;
using System.Diagnostics;
using System.IO;
using System.Windows.Forms;

internal static class MinerLauncher
{
    [STAThread]
    private static int Main()
    {
        string packageDirectory = AppDomain.CurrentDomain.BaseDirectory;
        string uiScript = Path.Combine(packageDirectory, "miner-ui-launch.ps1");
        string powershell = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.System),
            @"WindowsPowerShell\v1.0\powershell.exe");

        if (!File.Exists(uiScript))
        {
            return ShowError("Missing miner-ui-launch.ps1. Extract the complete BTC Native2 miner ZIP before starting the application.");
        }

        if (!File.Exists(powershell))
        {
            return ShowError("Windows PowerShell 5.1 is required to start the BTC Native2 mining dashboard.");
        }

        try
        {
            var startInfo = new ProcessStartInfo
            {
                FileName = powershell,
                Arguments = "-NoProfile -STA -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + uiScript + "\"",
                WorkingDirectory = packageDirectory,
                UseShellExecute = false,
                CreateNoWindow = true,
                WindowStyle = ProcessWindowStyle.Hidden,
            };

            using (Process uiProcess = Process.Start(startInfo))
            {
                if (uiProcess == null)
                {
                    return ShowError("Windows could not start the BTC Native2 mining dashboard.");
                }

                // Keep the EXE running for the lifetime of the dashboard.
                uiProcess.WaitForExit();
                return uiProcess.ExitCode;
            }
        }
        catch (Exception error)
        {
            return ShowError("Unable to start BTC Native2 Mining Studio.\n\n" + error.Message);
        }
    }

    private static int ShowError(string message)
    {
        MessageBox.Show(message, "BTC Native2 Mining Studio", MessageBoxButtons.OK, MessageBoxIcon.Error);
        return 1;
    }
}
