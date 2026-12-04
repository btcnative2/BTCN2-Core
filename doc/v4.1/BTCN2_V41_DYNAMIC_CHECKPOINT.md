# V4.1 checkpoint development prerelease — 2026-12-01

This prerelease adds explicit trusted capacity checkpoints, optional best-header checkpoints selected at each startup, and independent background RandomX verification. It is experimental and is not a production validation certification.

## Behavior

- Defaults: Qt enables dynamic header checkpoints on ordinary launch. The updated Mining Studio also enables them when `dynamic_capacity_checkpoint` is absent or null in its network settings; a saved `false` remains an opt-out. This applies to both mainnet and regtest profiles. The standalone daemon and Background Miner retain their disabled defaults. Historical version-2 header anchors are ignored.
- `-dnatrustedcapacitycheckpoint=<hash>` uses a hash independently verified on a trusted V4 mainnet or capacity-ticket regtest node. Block downloads wait for that hash on the best-header chain.
- `-dnadynamiccapacitycheckpoint=1` selects a provisional checkpoint from the first completed best-header chain each startup, without a configured block hash. Historical blocks through that session boundary skip foreground RandomX checks. All other normal block, transaction, UTXO, Merkle, and SHA validation still runs.
- The session boundary stays fixed: blocks above it receive full RandomX validation. Restarting with the mode enabled can select a newer best-header tip.
- Background verification independently checks active-chain RandomX tickets, saves progress periodically and on clean shutdown, and rewinds to the common ancestor on reorg. Invalid tickets cause block invalidation, attempted alternative-chain activation, and shutdown. Missing/pruned historical files leave the audit incomplete.
- The background audit consumes additional CPU and memory. A connected tip or `initialblockdownload=false` does not mean the RandomX audit has finished.
- Dynamic local anchors use version 4 and are ignored when starting without the experimental mode. Checkpoint data and background progress are stored per data directory; they are not automatically shared with new machines.

## Qt regtest example

Keep the existing data directory and wallet. Stop Qt cleanly before replacing its executable. Do not use the same data directory concurrently in Qt and Studio.

```powershell
$Qt = 'C:\BTCN2\btcnative2-qt.exe'
$Data = 'C:\BTCN2\data\regtest'
New-Item -ItemType Directory -Force -Path $Data | Out-Null
Start-Process -FilePath $Qt -ArgumentList @(
  "-datadir=$Data", '-regtest=1', '-dnaprivatetestnet=1',
  '-dnarequirecapacityticket=1', '-dnadynamiccapacitycheckpoint=1',
  '-server=1', '-autotor=1'
)
```

Configure a reachable peer on the same chain through `-addnode=<peer:port>` or the Bootstrap Invite UI. Tor needs an initial peer and a correct system clock. No private regtest host address is prescribed by this guide.

## Mining Studio

Stop mining and the node before upgrading, then start the new Studio with the same explicit `-DataDir`, `-RpcPort`, and `-P2PPort` values. Edit `miner-ui-v4-network.json` in that directory while the node is stopped. Preserve existing peers and preferences.

Studio explicitly passes its selected value to the daemon. To opt out, save
`"dynamic_capacity_checkpoint": false` in this file. Existing running nodes do
not change mode until they are stopped and started again. The historical
3 December release kept this option disabled by default; the later updated
Studio changes the default without overriding a saved choice.

```json
{
  "chain": "regtest",
  "dynamic_capacity_checkpoint": true,
  "peers": []
}
```

Use `"chain": "main"` for mainnet with a separate data directory. An explicit trusted hash is optional in dynamic mode. The Studio displays the selected network, provisional checkpoint, and background verification progress; its daemon and worker now use matching regtest RPC flags. Upgrading Studio can reuse its existing Tor/node without rejecting Tor solely because the one-file extraction directory changed.

## Monitoring

Run `getblockchaininfo` in Qt or the matching CLI:

- `headers`: best known header height.
- `blocks`: active-chain block height.
- `randomx_header_checkpoint_height`: provisional session boundary, or -1 while absent.
- `randomx_background_height`: independently audited RandomX history on the active chain.

History above the background height may still be assumed valid. An arbitrary peer's header chain does not prove historical RandomX validity, even with valid SHA chainwork. The experimental mode must not be presented as fully verified history until the audit catches up.

## Verification record

Windows x64 static builds completed for Qt, daemon, and CLI. Mining Studio one-file payload extraction and PowerShell syntax checks passed. Targeted isolated regtest tests verified:

1. A valid capacity-ticket block is audited independently; background progress survives restart.
2. A structurally valid SHA block missing its required capacity ticket, provisionally accepted under an explicit checkpoint, is detected by the background audit. The node shuts down and the invalid block is absent from the active chain after restart.
3. A fresh receiving node chooses its peer's best-header tip without a configured block hash, synchronizes and audits it; a subsequently mined block does not move the current session checkpoint; restarting selects the newer tip.

Reproducible Windows commands (Python and built binaries required):

```powershell
python contrib/dna/check-background-randomx.py --bin C:\build-v41\bin\RelWithDebInfo
python contrib/dna/check-dynamic-checkpoint.py --bin C:\build-v41\bin\RelWithDebInfo
```

These tests use separate temporary data directories and fixed local test ports 39982-39986. They do not stop the user's normal nodes. Full adversarial reorg coverage, production mainnet chain validation, long-duration load testing, Linux execution of these Windows packaging tests, and exhaustive pruning/failure testing remain unverified. Older phase reports describe earlier binaries.

## Release integrity

Assets are unsigned Windows binaries. Verify downloads against `RELEASE_SHA256SUMS.txt` from the same prerelease. The core and Studio archives contain runtime executables/scripts and licensing material; user wallets, blockchain databases, Tor identities, RPC cookies, and test data are not distributed.
