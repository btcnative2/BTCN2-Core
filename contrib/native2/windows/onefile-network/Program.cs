using System.Diagnostics;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;

namespace BTCN2.OneFileNetwork;

internal static class Program
{
    private static int Main(string[] args)
    {
        if (args.Length == 1 && args[0] == "--verify-payload")
        {
            try { PackageCache.Prepare(null); return 0; }
            catch { return 1; }
        }
        var testMode = args.Length == 3 && args[0] == "--test-mode" && args[1] == "--data-dir" && Path.IsPathFullyQualified(args[2]);
        if (args.Length != 0 && !testMode) return 2;
        try
        {
            var appDir = PackageCache.Prepare(null);
            return OneFileLauncher.RunAsync(appDir, testMode, testMode ? args[2] : null).GetAwaiter().GetResult();
        }
        catch (Exception error) { MessageBox.Show(error.Message, "BTCN2 Core"); return 1; }
    }
}

internal static class OneFileLauncher
{
    public static async Task<int> RunAsync(string appDir, bool testMode, string? dataDir)
    {
        try
        {
            await RunWalletAsync(appDir, testMode, dataDir);
            return 0;
        }
        catch (Exception error)
        {
            if (testMode && !string.IsNullOrWhiteSpace(dataDir))
            {
                Directory.CreateDirectory(dataDir);
                File.WriteAllText(Path.Combine(dataDir, "onefile-test-error.txt"), error.ToString());
            }
            else MessageBox.Show(error.Message, "BTCN2 Core");
            return 1;
        }
    }

    private static async Task RunWalletAsync(string appDir, bool testMode, string? dataDir)
    {
        var publicScript = Path.Combine(appDir, "Start-V4-Public-Qt.ps1");
        var script = File.Exists(publicScript) ? publicScript : Path.Combine(appDir, "Start-V4-Network-Qt.ps1");
        var shell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
        var info = new ProcessStartInfo(shell)
        {
            WorkingDirectory = appDir,
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
        };
        foreach (var arg in new[] { "-NoProfile", "-STA", "-ExecutionPolicy", "Bypass", "-File", script }) info.ArgumentList.Add(arg);
        if (testMode)
        {
            info.ArgumentList.Add("-TestMode");
            info.ArgumentList.Add("-DataDir");
            info.ArgumentList.Add(dataDir!);
        }
        using var process = Process.Start(info) ?? throw new InvalidOperationException("Unable to start Windows PowerShell.");
        var errors = process.StandardError.ReadToEndAsync();
        await process.StandardOutput.ReadToEndAsync();
        await process.WaitForExitAsync();
        var errorText = await errors;
        if (process.ExitCode != 0) throw new InvalidOperationException("The wallet or network launcher stopped: " + errorText.Trim());
    }
}

internal static class PackageCache
{
    public static string Prepare(Action<string>? status)
    {
        var baseDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BTCNative2", "QtV4-OneFile-Network");
        Directory.CreateDirectory(baseDir);
        using var payload = OpenPayload();
        var tag = Convert.ToHexString(SHA256.HashData(payload));
        var appDir = Path.Combine(baseDir, "app-" + tag[..12]);
        var marker = Path.Combine(appDir, ".package-sha256");
        if (Directory.Exists(appDir))
        {
            if (!File.Exists(marker) || File.ReadAllText(marker).Trim() != tag)
                throw new InvalidOperationException("The wallet cache is incomplete: " + appDir);
            VerifyManifest(appDir);
            return appDir;
        }

        status?.Invoke("Extracting Qt and the network helper for the first run…");
        var tempDir = Path.Combine(baseDir, "staging-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tempDir);
        try
        {
            using var stream = OpenPayload();
            ZipFile.ExtractToDirectory(stream, tempDir);
            var roots = Directory.GetDirectories(tempDir);
            if (roots.Length != 1 || Directory.GetFiles(tempDir).Length != 0)
                throw new InvalidOperationException("The wallet package has an invalid directory structure.");
            var extracted = roots[0];
            VerifyManifest(extracted);
            File.WriteAllText(Path.Combine(extracted, ".package-sha256"), tag);
            Directory.Move(extracted, appDir);
            Directory.Delete(tempDir);
            return appDir;
        }
        catch
        {
            if (Directory.Exists(tempDir)) Directory.Delete(tempDir, recursive: true);
            throw;
        }
    }

    private static Stream OpenPayload() =>
        Assembly.GetExecutingAssembly().GetManifestResourceStream("BTCN2.Payload.zip")
        ?? throw new InvalidOperationException("The embedded Qt package is missing from the EXE.");

    private static void VerifyManifest(string root)
    {
        var manifest = Path.Combine(root, "SHA256SUMS.txt");
        if (!File.Exists(manifest)) throw new InvalidOperationException("The SHA256 manifest is missing.");
        var expectedFiles = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (var line in File.ReadLines(manifest))
        {
            if (line.Length < 67 || line[64..66] != "  ")
                throw new InvalidOperationException("The SHA256 manifest is invalid.");
            var relative = line[66..].Replace('/', Path.DirectorySeparatorChar);
            var path = Path.GetFullPath(Path.Combine(root, relative));
            if (!path.StartsWith(Path.GetFullPath(root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase)
                || !expectedFiles.Add(path))
                throw new InvalidOperationException("The package contains an invalid file name.");
            using var file = File.OpenRead(path);
            var actual = Convert.ToHexString(SHA256.HashData(file));
            if (!actual.Equals(line[..64], StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("SHA256 mismatch: " + relative);
        }
        var publicPackage = expectedFiles.Contains(Path.GetFullPath(Path.Combine(root, "Start-V4-Public-Qt.ps1")));
        var required = publicPackage
            ? new[] { "app\\btcnative2-qt.exe", "app\\bin\\bitcoin-cli.exe", "btcn2-peers.txt", "Start-V4-Public-Qt.ps1" }
            : new[] { "app\\btcnative2-qt.exe", "app\\bin\\bitcoin-cli.exe", "btcn2-network.exe", "Start-V4-Network-Qt.ps1" };
        foreach (var requiredFile in required)
            if (!expectedFiles.Contains(Path.GetFullPath(Path.Combine(root, requiredFile))))
                throw new InvalidOperationException("Wallet component is missing: " + requiredFile);
        var allowed = new HashSet<string>(expectedFiles, StringComparer.OrdinalIgnoreCase)
        {
            manifest,
            Path.Combine(root, ".package-sha256"),
        };
        foreach (var file in Directory.EnumerateFiles(root, "*", SearchOption.AllDirectories))
            if (!allowed.Contains(file)) throw new InvalidOperationException("Unexpected file in the wallet cache: " + file);
    }
}
