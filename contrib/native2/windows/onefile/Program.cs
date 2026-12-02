using System.Diagnostics;
using System.IO.Compression;
using System.Reflection;
using System.Security.Cryptography;
using System.Text;
using System.Windows.Forms;

namespace BTCN2.OneFile;

internal static class Program
{
    [STAThread]
    private static void Main()
    {
        ApplicationConfiguration.Initialize();
        Application.Run(new LaunchWindow());
    }
}

internal sealed class LaunchWindow : Form
{
    private readonly Label _message;

    public LaunchWindow()
    {
        Text = "BTCN2 Core v4.1.0";
        Icon = System.Drawing.Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        Width = 540;
        Height = 145;
        StartPosition = FormStartPosition.CenterScreen;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
        MinimizeBox = false;
        _message = new Label { Left = 20, Top = 22, Width = 480, Height = 42, Text = "Preparing BTCN2 Core v4.1.0…" };
        var progress = new ProgressBar { Left = 20, Top = 73, Width = 480, Height = 18, Style = ProgressBarStyle.Marquee };
        Controls.Add(_message);
        Controls.Add(progress);
        Shown += async (_, _) => await LaunchAsync();
    }

    private void Status(string value)
    {
        if (IsDisposed) return;
        if (InvokeRequired) BeginInvoke(() => _message.Text = value);
        else _message.Text = value;
    }

    private async Task LaunchAsync()
    {
        try
        {
            var appDir = await Task.Run(PreparePackage);
            Status("Opening the V4 wallet and connecting to the Tailscale peer…");
            var output = await RunStarterAsync(Path.Combine(appDir, "Start-V4-OneFile.ps1"));
            if (!output.Contains("Ready profile=", StringComparison.Ordinal) &&
                !output.Contains("AlreadyRunning profile=", StringComparison.Ordinal))
                throw new InvalidOperationException("Launcher did not confirm that the V4 wallet is ready.\n" + output);
            Close();
        }
        catch (Exception error)
        {
            MessageBox.Show(this, error.Message, "Unable to open BTCN2 Core v4.1.0", MessageBoxButtons.OK, MessageBoxIcon.Error);
            Close();
        }
    }

    private string PreparePackage()
    {
        var baseDir = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "BTCNative2", "QtV4-OneFile");
        Directory.CreateDirectory(baseDir);
        using var payloadResource = Assembly.GetExecutingAssembly().GetManifestResourceStream("BTCN2.Payload.zip")
            ?? throw new InvalidOperationException("Embedded Qt package is missing.");
        var packageTag = Convert.ToHexString(SHA256.HashData(payloadResource));
        using var scriptResource = Assembly.GetExecutingAssembly().GetManifestResourceStream("BTCN2.Start.ps1")
            ?? throw new InvalidOperationException("Embedded launcher is missing.");
        using var scriptBuffer = new MemoryStream();
        scriptResource.CopyTo(scriptBuffer);
        var scriptBytes = scriptBuffer.ToArray();
        var scriptTag = Convert.ToHexString(SHA256.HashData(scriptBytes));
        var combinedTag = packageTag + ":" + scriptTag;
        var appDir = Path.Combine(baseDir, "app-" + packageTag[..8] + "-" + scriptTag[..8]);
        var marker = Path.Combine(appDir, ".package-sha256");
        if (File.Exists(marker) && File.ReadAllText(marker).Trim() == combinedTag &&
            File.Exists(Path.Combine(appDir, "btcnative2-qt.exe")) &&
            File.Exists(Path.Combine(appDir, "Start-V4-OneFile.ps1"))) return appDir;

        if (Directory.Exists(appDir)) throw new InvalidOperationException($"The app cache is incomplete: {appDir}");
        Status("Extracting Qt libraries for the first run…");
        var tempDir = Path.Combine(baseDir, "staging-" + Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(tempDir);
        using (var stream = Assembly.GetExecutingAssembly().GetManifestResourceStream("BTCN2.Payload.zip")
               ?? throw new InvalidOperationException("Embedded Qt package is missing."))
        {
            ZipFile.ExtractToDirectory(stream, tempDir);
        }
        var roots = Directory.GetDirectories(tempDir);
        if (roots.Length != 1) throw new InvalidOperationException("Embedded package has an unexpected directory layout.");
        var extracted = roots[0];
        VerifyManifest(extracted);
        File.WriteAllBytes(Path.Combine(extracted, "Start-V4-OneFile.ps1"), scriptBytes);
        File.WriteAllText(Path.Combine(extracted, ".package-sha256"), combinedTag, Encoding.ASCII);
        Directory.Move(extracted, appDir);
        Directory.Delete(tempDir);
        return appDir;
    }

    private static void VerifyManifest(string root)
    {
        var manifest = Path.Combine(root, "SHA256SUMS.txt");
        if (!File.Exists(manifest)) throw new InvalidOperationException("Package checksum list is missing.");
        foreach (var line in File.ReadLines(manifest))
        {
            var split = line.IndexOf("  ", StringComparison.Ordinal);
            if (split != 64) throw new InvalidOperationException("Malformed package checksum list.");
            var expected = line[..split];
            var relative = line[(split + 2)..].Replace('/', Path.DirectorySeparatorChar);
            var path = Path.GetFullPath(Path.Combine(root, relative));
            if (!path.StartsWith(Path.GetFullPath(root) + Path.DirectorySeparatorChar, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("Package entry leaves the app directory.");
            using var file = File.OpenRead(path);
            var actual = Convert.ToHexString(SHA256.HashData(file));
            if (!actual.Equals(expected, StringComparison.OrdinalIgnoreCase))
                throw new InvalidOperationException("Package checksum mismatch: " + relative);
        }
    }

    private static async Task<string> RunStarterAsync(string script)
    {
        var shell = Path.Combine(Environment.SystemDirectory, "WindowsPowerShell", "v1.0", "powershell.exe");
        var info = new ProcessStartInfo(shell)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardOutput = true,
            RedirectStandardError = true,
        };
        foreach (var arg in new[] { "-NoProfile", "-STA", "-ExecutionPolicy", "Bypass", "-File", script }) info.ArgumentList.Add(arg);
        using var process = Process.Start(info) ?? throw new InvalidOperationException("Could not start Windows PowerShell.");
        var stdout = process.StandardOutput.ReadToEndAsync();
        var stderr = process.StandardError.ReadToEndAsync();
        await process.WaitForExitAsync();
        var output = (await stdout) + "\n" + (await stderr);
        if (process.ExitCode != 0) throw new InvalidOperationException(output.Trim());
        return output;
    }
}
