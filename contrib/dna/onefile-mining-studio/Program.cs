using System.Diagnostics;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;

namespace BTCN2.MiningStudio.OneFile;

internal static class Program
{
    [STAThread]
    private static int Main(string[] args)
    {
        try
        {
            var appDir = PreparePackage();
            if (args.Length == 1 && args[0] == "--verify-payload") return 0;
            var startInfo = new ProcessStartInfo(Path.Combine(appDir, "BTCN2-Mining-Studio-V4.exe"))
            {
                WorkingDirectory = appDir,
                UseShellExecute = false,
            };
            foreach (var argument in args) startInfo.ArgumentList.Add(argument);
            _ = Process.Start(startInfo) ?? throw new InvalidOperationException("Unable to start BTCN2 Mining Studio.");
            return 0;
        }
        catch (Exception error)
        {
            MessageBox.Show(error.Message, "BTCN2 Mining Studio V4.1 Mainnet");
            return 1;
        }
    }

    private static string PreparePackage()
    {
        var baseDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),
            "BTCNative2-V4.1", "MiningStudio-OneFile");
        Directory.CreateDirectory(baseDir);
        using var payload = OpenPayload();
        var tag = Convert.ToHexString(SHA256.HashData(payload));
        var appDir = Path.Combine(baseDir, "app-" + tag[..12]);
        var marker = Path.Combine(appDir, ".package-sha256");
        if (Directory.Exists(appDir))
        {
            if (!File.Exists(marker) || File.ReadAllText(marker).Trim() != tag)
                throw new InvalidOperationException("The Mining Studio cache is incomplete: " + appDir);
            VerifyManifest(appDir);
            return appDir;
        }

        var tempDir = Path.Combine(baseDir, "staging-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tempDir);
        try
        {
            using var stream = OpenPayload();
            ZipFile.ExtractToDirectory(stream, tempDir);
            var roots = Directory.GetDirectories(tempDir);
            if (roots.Length != 1 || Directory.GetFiles(tempDir).Length != 0)
                throw new InvalidOperationException("The embedded Mining Studio package is invalid.");
            VerifyManifest(roots[0]);
            File.WriteAllText(Path.Combine(roots[0], ".package-sha256"), tag);
            Directory.Move(roots[0], appDir);
            Directory.Delete(tempDir);
            return appDir;
        }
        catch
        {
            if (Directory.Exists(tempDir)) Directory.Delete(tempDir, true);
            throw;
        }
    }

    private static Stream OpenPayload() =>
        Assembly.GetExecutingAssembly().GetManifestResourceStream("BTCN2.Mining.Payload.zip")
        ?? throw new InvalidOperationException("The embedded Mining Studio package is missing.");

    private static void VerifyManifest(string root)
    {
        var manifest = Path.Combine(root, "SHA256SUMS.txt");
        if (!File.Exists(manifest)) throw new InvalidOperationException("The SHA256 manifest is missing.");
        foreach (var line in File.ReadLines(manifest))
        {
            if (line.Length < 67 || line[64..66] != "  ")
                throw new InvalidOperationException("The SHA256 manifest is invalid.");
            var relative = line[66..].Replace('/', Path.DirectorySeparatorChar);
            var path = Path.GetFullPath(Path.Combine(root, relative));
            if (!path.StartsWith(Path.GetFullPath(root) + Path.DirectorySeparatorChar,
                    StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("The package contains an invalid path.");
            using var file = File.OpenRead(path);
            if (!Convert.ToHexString(SHA256.HashData(file)).Equals(line[..64], StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("SHA256 mismatch: " + relative);
        }
        foreach (var required in new[] { "BTCN2-Mining-Studio-V4.exe", "bin\\btcnative2d.exe", "bin\\bitcoin-cli.exe" })
            if (!File.Exists(Path.Combine(root, required)))
                throw new InvalidOperationException("Mining Studio component is missing: " + required);
    }
}
