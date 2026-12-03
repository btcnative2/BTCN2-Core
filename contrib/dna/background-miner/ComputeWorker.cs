// Copyright (c) 2026 BTC Native2 contributors
// Windows GUI-subsystem host: no window, tray, service or startup registration.
using System;
using System.Collections.Generic;
using System.IO;
using System.Management.Automation;
using System.Management.Automation.Runspaces;
using System.Reflection;
using System.Text;
using System.Security.Cryptography;
using System.Threading;

[assembly: AssemblyTitle("BTCN2 Background Mining Worker")]
[assembly: AssemblyDescription("BTC Native2 SHA-256d / RandomX mining worker and node controller")]
[assembly: AssemblyCompany("BTC Native2 Contributors")]
[assembly: AssemblyProduct("BTCN2 V4.1 Background Miner")]
[assembly: AssemblyVersion("4.1.0.0")]

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        string data = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BTCNative2-V4.1-BackgroundMiner");
        string log = null;
        Mutex workerLock = null;
        bool ownsLock = false;
        try
        {
            var options = new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase);
            bool worker = false;
            for (int i = 0; i < args.Length; i++)
            {
                if (args[i].Equals("-WorkerMode", StringComparison.OrdinalIgnoreCase)) { worker = true; continue; }
                string key = args[i].TrimStart('-');
                if (Array.IndexOf(new[] { "Action", "DataDir", "RpcPort", "P2PPort", "ShaAddress", "RewardAddress", "RXTries", "SHATries", "MaxBlocks", "Peer", "Invite" }, key) < 0 || ++i >= args.Length)
                    throw new ArgumentException("Unknown or incomplete argument. See README-BACKGROUND.md.");
                if (options.ContainsKey(key)) throw new ArgumentException("Duplicate argument: " + key);
                options.Add(key, args[i]);
            }
            if (options.ContainsKey("DataDir")) data = Path.GetFullPath(options["DataDir"]);
            Directory.CreateDirectory(data);
            log = Path.Combine(data, worker ? "background-worker.log" : "background-controller.log");
            if (worker)
            {
                string identity;
                using (SHA256 sha = SHA256.Create()) identity = BitConverter.ToString(sha.ComputeHash(Encoding.UTF8.GetBytes(data.ToUpperInvariant()))).Replace("-", "");
                workerLock = new Mutex(false, "Local\\BTCN2-BackgroundWorker-" + identity);
                try { ownsLock = workerLock.WaitOne(0); }
                catch (AbandonedMutexException) { ownsLock = true; }
                if (!ownsLock) throw new InvalidOperationException("A worker already owns this data directory.");
            }
            Environment.SetEnvironmentVariable("PSModulePath", Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.Windows), @"System32\WindowsPowerShell\v1.0\Modules"));
            string action = options.ContainsKey("Action") ? options["Action"] : "StartMining";
            if (Array.IndexOf(new[] { "StartMining", "StopMining", "StartNode", "StopNode", "Status", "SetRewardAddress", "AddPeer", "ImportBootstrapInvite" }, action) < 0)
                throw new ArgumentException("Unsupported action.");
            string root = AppDomain.CurrentDomain.BaseDirectory;
            var session = InitialSessionState.CreateDefault();
            // Only this hosted runspace; machine/user execution policies are unchanged.
            session.ExecutionPolicy = Microsoft.PowerShell.ExecutionPolicy.RemoteSigned;
            using (Runspace runspace = RunspaceFactory.CreateRunspace(session))
            using (PowerShell ps = PowerShell.Create())
            {
                runspace.Open();
                ps.Runspace = runspace;
                ps.AddCommand(Path.Combine(root, worker ? "miner-ui-v4-worker.ps1" : "miner-ui-v4-controller.ps1"));
                ps.AddParameter("DataDir", data);
                ps.AddParameter("RpcPort", options.ContainsKey("RpcPort") ? int.Parse(options["RpcPort"]) : 19631);
                if (!worker)
                {
                    ps.AddParameter("Action", action).AddParameter("BackgroundWorker");
                    ps.AddParameter("P2PPort", options.ContainsKey("P2PPort") ? int.Parse(options["P2PPort"]) : 19632);
                }
                foreach (var option in options)
                {
                    if (option.Key == "Action" || option.Key == "DataDir" || option.Key == "RpcPort" || option.Key == "P2PPort") continue;
                    if (option.Key == "RXTries" || option.Key == "SHATries" || option.Key == "MaxBlocks") ps.AddParameter(option.Key, int.Parse(option.Value));
                    else ps.AddParameter(option.Key, option.Value);
                }
                var output = new PSDataCollection<PSObject>();
                object logLock = new object();
                output.DataAdded += delegate(object sender, DataAddedEventArgs e)
                {
                    lock (logLock) File.AppendAllText(log, output[e.Index] + Environment.NewLine, Encoding.UTF8);
                };
                ps.Streams.Error.DataAdded += delegate(object sender, DataAddedEventArgs e)
                {
                    lock (logLock) File.AppendAllText(log, "ERROR: " + ps.Streams.Error[e.Index] + Environment.NewLine, Encoding.UTF8);
                };
                ps.Streams.Warning.DataAdded += delegate(object sender, DataAddedEventArgs e)
                {
                    lock (logLock) File.AppendAllText(log, "WARNING: " + ps.Streams.Warning[e.Index] + Environment.NewLine, Encoding.UTF8);
                };
                ps.EndInvoke(ps.BeginInvoke<PSObject, PSObject>(null, output));
                if (!worker && output.Count > 0)
                {
                    string response = Path.Combine(data, "background-" + action.ToLowerInvariant() + ".json");
                    File.WriteAllText(response, output[output.Count - 1].ToString(), Encoding.UTF8);
                }
                return ps.HadErrors ? 1 : 0;
            }
        }
        catch (Exception ex)
        {
            if (log == null) log = Path.Combine(Path.GetTempPath(), "BTCN2-BackgroundMiner-error.log");
            try { File.AppendAllText(log, DateTime.UtcNow.ToString("o") + " " + ex.Message + Environment.NewLine); } catch { }
            return 1;
        }
        finally
        {
            if (ownsLock) workerLock.ReleaseMutex();
            if (workerLock != null) workerLock.Dispose();
        }
    }
}
