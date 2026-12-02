// Copyright (c) 2026 BTC Native2 contributors
// A windowless Windows launcher for the portable WPF mining dashboard.
using System;
using System.Diagnostics;
using System.IO;
using System.Windows.Forms;

internal static class MinerLauncher
{
    [STAThread]
    private static int Main(string[] args)
    {
        string packageDirectory = AppDomain.CurrentDomain.BaseDirectory;
        string uiScript = Path.Combine(packageDirectory, "miner-ui-v4-launch.ps1");
        string powershell = Path.Combine(
            Environment.GetFolderPath(Environment.SpecialFolder.System),
            @"WindowsPowerShell\v1.0\powershell.exe");

        if (!File.Exists(uiScript))
        {
            return ShowError("Missing miner-ui-v4-launch.ps1. Extract the complete BTC Native2 V4.1 mainnet ZIP before starting the application.");
        }

        if (!File.Exists(powershell))
        {
            return ShowError("Windows PowerShell 5.1 is required to start the BTC Native2 mining dashboard.");
        }

        try
        {
            string launchArguments = BuildLaunchArguments(args);
            var startInfo = new ProcessStartInfo
            {
                FileName = powershell,
                Arguments = "-NoProfile -STA -ExecutionPolicy Bypass -WindowStyle Hidden -File \"" + uiScript + "\"" + launchArguments,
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

    private static string BuildLaunchArguments(string[] args)
    {
        if (args.Length == 0) return string.Empty;
        if (args.Length % 2 != 0) throw new ArgumentException("Mining Studio options require a value.");

        string result = string.Empty;
        for (int index = 0; index < args.Length; index += 2)
        {
            string name = args[index];
            string value = args[index + 1];
            if (name == "-DataDir")
            {
                if (value.IndexOf('"') >= 0) throw new ArgumentException("Invalid data directory.");
                result += " -DataDir \"" + value + "\"";
            }
            else if (name == "-RpcPort" || name == "-P2PPort")
            {
                int port;
                if (!int.TryParse(value, out port) || port < 1 || port > 65535)
                    throw new ArgumentException("Invalid port: " + value);
                result += " " + name + " " + port;
            }
            else throw new ArgumentException("Unknown Mining Studio option: " + name);
        }
        return result;
    }

    private static int ShowError(string message)
    {
        MessageBox.Show(message, "BTC Native2 Mining Studio", MessageBoxButtons.OK, MessageBoxIcon.Error);
        return 1;
    }
}
