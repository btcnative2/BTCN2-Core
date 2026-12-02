# Copyright (c) 2026 BTC Native2 contributors
# Isolated regression test for V3 worker RPC timeout, coordinator-busy and stop recovery.
# Uses a mock RPC executable and never connects to a running BTCN2 node or wallet.
param()

$ErrorActionPreference = 'Stop'
$sourceWorker = Join-Path $PSScriptRoot 'miner-ui-v3-worker.ps1'
$temp = Join-Path $env:TEMP ("BTCN2-v3-rpc-recovery-" + [guid]::NewGuid().ToString('N'))
$bin = Join-Path $temp 'bin'
$mockExe = Join-Path $bin 'bitcoin-cli.exe'
$worker = Join-Path $temp 'miner-ui-v3-worker.ps1'
$address = 'tbtn21qphrvw8qgvldhz357mc9hkff5fg9t8c03vkwhfk'

$source = @'
using System;
using System.IO;
using System.Linq;

public class MockNative2Cli {
    public static int Main(string[] args) {
        var dataArg = args.FirstOrDefault(arg => arg.StartsWith("-datadir=", StringComparison.OrdinalIgnoreCase));
        if (dataArg == null) return 10;
        var dir = dataArg.Substring("-datadir=".Length);
        var heightFile = Path.Combine(dir, "height.txt");
        var callsFile = Path.Combine(dir, "mine-calls.txt");
        var modeFile = Path.Combine(dir, "mode.txt");
        var command = args.FirstOrDefault(arg => arg == "getblockcount" || arg == "getblockhash" ||
            arg == "getblock" || arg == "dnasameattemptmine");
        switch (command) {
            case "getblockcount":
                Console.WriteLine(File.ReadAllText(heightFile));
                return 0;
            case "getblockhash":
                Console.WriteLine(new string('a', 64));
                return 0;
            case "getblock":
                var address = File.ReadAllText(Path.Combine(dir, "address.txt")).Trim();
                Console.WriteLine("{\"height\":4,\"nonce\":77,\"tx\":[{\"vout\":[{\"value\":50,\"scriptPubKey\":{\"address\":\"" + address + "\"}}]}]}");
                return 0;
            case "dnasameattemptmine":
                int calls = File.Exists(callsFile) ? int.Parse(File.ReadAllText(callsFile)) : 0;
                File.WriteAllText(callsFile, (++calls).ToString());
                var mode = File.Exists(modeFile) ? File.ReadAllText(modeFile).Trim() : "recover";
                if (mode == "permanent") {
                    Console.Error.WriteLine("error code: -8 error message: invalid worker configuration");
                    return 1;
                }
                if (mode == "always_busy") {
                    Console.Error.WriteLine("error code: -32600 error message: DNA regtest mining coordinator is busy");
                    return 1;
                }
                if (calls == 1) {
                    File.WriteAllText(heightFile, "4");
                    Console.Error.WriteLine("error: timeout on transient error: Could not connect to the server 127.0.0.1 (timeout reached)");
                    return 1;
                }
                if (calls < 4) {
                    Console.Error.WriteLine("error code: -32600 error message: DNA regtest mining coordinator is busy");
                    return 1;
                }
                File.WriteAllText(heightFile, "5");
                Console.WriteLine("{\"blockhash\":\"" + new string('b', 64) + "\",\"height\":5,\"nonce\":8,\"sha_attempts\":14,\"sha_candidates\":5,\"rx_digest_be\":\"" + new string('c', 64) + "\",\"sha_subsidy_sats\":5000000000,\"coinbase_sats\":5000000000,\"randomx_blocks_created\":0}");
                return 0;
            default:
                Console.Error.WriteLine("Unexpected RPC method");
                return 11;
        }
    }
}
'@

function Run-WorkerTest([string]$Name, [string]$Mode, [int]$MaxBlocks, [bool]$RequestStop) {
    $data = Join-Path $temp $Name
    New-Item -ItemType Directory -Path $data -Force | Out-Null
    [IO.File]::WriteAllText((Join-Path $data 'height.txt'), '3')
    [IO.File]::WriteAllText((Join-Path $data 'mode.txt'), $Mode)
    [IO.File]::WriteAllText((Join-Path $data 'address.txt'), $address)
    $stdout = Join-Path $temp "$Name-stdout.log"
    $stderr = Join-Path $temp "$Name-stderr.log"
    $argsList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', ('"' + $worker + '"'),
        '-DataDir', ('"' + $data + '"'), '-RpcPort', '30371',
        '-ShaAddress', $address, '-MaxBlocks', "$MaxBlocks", '-RetryBaseSeconds', '1')
    $process = Start-Process -FilePath 'powershell.exe' -ArgumentList $argsList -PassThru `
        -RedirectStandardOutput $stdout -RedirectStandardError $stderr -WindowStyle Hidden
    try {
        if ($RequestStop) {
            Start-Sleep -Seconds 3
            Set-Content -LiteralPath (Join-Path $data 'miner-ui-v3-stop.request') -Value 'stop' -Encoding Ascii
        }
        if (!$process.WaitForExit(60000)) { throw "$Name worker did not exit within 60 seconds" }
        $process.Refresh()
        if ($null -ne $process.ExitCode -and $process.ExitCode -ne 0) {
            throw "$Name worker exited $($process.ExitCode): $(Get-Content $stdout -Raw) $(Get-Content $stderr -Raw)"
        }
        $state = Get-Content (Join-Path $data 'miner-ui-v3-state.json') -Raw | ConvertFrom-Json
        return [pscustomobject]@{
            state = $state
            calls = [int](Get-Content (Join-Path $data 'mine-calls.txt') -Raw)
            output = (Get-Content $stdout -Raw)
            warnings = (Get-Content $stderr -Raw)
        }
    } finally {
        if (!$process.HasExited) { $process.Kill(); $process.WaitForExit() }
        $process.Dispose()
    }
}

$passed = $false
try {
    New-Item -ItemType Directory -Path $bin -Force | Out-Null
    Copy-Item -LiteralPath $sourceWorker -Destination $worker
    Add-Type -TypeDefinition $source -OutputAssembly $mockExe -OutputType ConsoleApplication

    $recover = Run-WorkerTest 'recover' 'recover' 2 $false
    if ($recover.calls -ne 4 -or $recover.state.blocks_mined -ne 2 -or
        $recover.state.recovered_blocks -ne 1 -or !$recover.state.stopped -or
        $recover.state.last_block.height -ne 5 -or
        $recover.output -notmatch 'V3 block recovered height=4' -or
        $recover.output -notmatch 'V3 block 5') {
        throw "Worker failed timeout/busy recovery test: $($recover | ConvertTo-Json -Depth 6)"
    }

    $stop = Run-WorkerTest 'stop' 'always_busy' 0 $true
    if ($stop.calls -lt 1 -or !$stop.state.stopped -or $stop.warnings -match 'Stopping V3 miner after six') {
        throw 'Worker failed cooperative stop during coordinator-busy backoff'
    }

    $fatal = Run-WorkerTest 'fatal' 'permanent' 0 $false
    if ($fatal.calls -ne 6 -or !$fatal.state.stopped -or
        $fatal.warnings -notmatch 'six consecutive non-transient RPC errors') {
        throw 'Worker failed permanent RPC error limit test'
    }

    Write-Output 'PASS timeout and busy are retried, lost block is reconciled, mining resumes'
    Write-Output 'PASS stop request interrupts retry backoff'
    Write-Output 'PASS six permanent errors stop the worker'
    $passed = $true
} finally {
    if ($passed) {
        Remove-Item -LiteralPath $temp -Recurse -Force -ErrorAction SilentlyContinue
    } else {
        Write-Warning "V3 worker regression test diagnostic files: $temp"
    }
}
