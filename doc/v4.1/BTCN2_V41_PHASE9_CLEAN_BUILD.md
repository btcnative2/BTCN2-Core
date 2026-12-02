# BTCN2 V4.1 Phase 9 Clean Build

Date: 2026-11-30

## Result

Phase 9 produced new Release binaries from the isolated V4.1 source snapshot under the neutral build root `C:\BTCN2V41`. The active V4 repository, wallet, blockchain data, and old binaries were not overwritten. No artifact was uploaded or published.

Core, CLI, wallet, Qt Wallet, Mining Studio OneFile, the portable Mining Studio package, and the Stratum Bridge package were rebuilt or staged from the clean build. The generated packages passed checksum, archive-content, dependency, metadata, personal-string, and smoke checks described below.

## Build evidence

- Generator: Ninja; configuration: Release; build completed 544/544 targets with one job.
- Core/Qt build options included daemon, CLI, wallet, Qt GUI, and QR support. Tests were disabled for this packaging build because the complete source test suites had already passed Phase 5.
- `btcnative2d.exe`: version 4.1.0, SHA-256 `EAE00F4A4E6C815D2C048EB95CEE1F2675F2D43A1A63F8F08BF04D1AF5EE7119`.
- `bitcoin-cli.exe`: version 4.1.0, SHA-256 `C11E19D0E8D75C63546F1A60FEFFBE98A6C8E286F99D9C4FDFD6E91860DC04AC`.
- `bitcoin-wallet.exe`: version 4.1.0, SHA-256 `7F64BE5EFD16F7403FF9A88B871E55CC4DFA9253FEF1D880B408DB03F0115A81`.
- `btcnative2-qt.exe`: version 4.1.0, SHA-256 `62B2BF9618B5A2A9CB0FC13EE26184E48EF91FEAFA5CEC98868E386F3C7D839B`.
- Mining Studio OneFile reports product `BTCN2 Mining Studio V4.1`, version 4.1.0.0, and `--verify-payload` returned exit code 0.
- Stratum scripts passed Python bytecode compilation and 3/3 headless bridge logic tests. The package documents its Python 3.10+ with tkinter runtime requirement.

The packaging audit initially found missing application-local MSVC, libevent, and SQLite runtime DLLs. `package-windows-v4-mining-studio.ps1` was corrected to require and package those dependencies. The final dependency scan reports zero missing non-system imports for Core, CLI, wallet, Qt Wallet, and the Mining Studio node/CLI payload.

## Final release assets

| Asset | Bytes | SHA-256 |
|---|---:|---|
| `BTCN2-V4.1-Windows-x64.zip` | 37,400,799 | `E6567246F0F933B098889C34FEEF146A59A32883960AE62ADF871E5B21CA1F6A` |
| `BTCN2-Mining-Studio-V4.1.exe` | 66,361,958 | `ECF6C3F48CA0BDB37BCD547387B0E7BAD0700B4E135FB490615806962F3B807E` |
| `BTCN2-Mining-Studio-V4.1-portable.zip` | 14,567,688 | `98B8FB2E944145D06FEEC9E247EB9293BEC79595F8EF57A1CD097E6A98B04FE7` |
| `BTCN2-V4.1-Stratum-Bridge.zip` | 8,949 | `48A4548D19F54CCE3C255809F2BAA1A7F1C83529C66E8D4E834095DE5CDC9EA3` |

The machine-readable asset manifest is `C:\BTCN2V41\release\RELEASE_SHA256SUMS.txt`. The Core/Qt package contains its own 41-file checksum manifest; all 41 entries passed. The final Mining Studio stage contains a 41-entry payload manifest; all 41 entries passed.

## Package audit

- All three ZIP files were inspected: 42 Core/Qt entries, 42 Mining Studio entries, and 5 Stratum entries.
- Forbidden package entries found: 0. The checks covered `.git`, PDB files, `wallet.dat`, `peers.dat`, `.cookie`, `debug.log`, `blocks`, and `chainstate`.
- ASCII and UTF-16 scans found zero matches for the known personal IPv4, old IPv6, Tailscale hostname/tail ID/IPs, personal Windows profile path, and personal Codex workspace path.
- PE debug inspection found no personal path and no PDB reference in the four BTCN2 executables. A neutral `C:\BTCN2V41` build path remains in PE metadata; it contains no username or personal directory.
- The packaged binaries are not Authenticode-signed. SHA-256 manifests are therefore mandatory for any test distribution.
- The packaged Mining Studio daemon started from its package with a new isolated data directory, reported the expected DNA regtest genesis `5017f6b67e20dd5f494a8e830635a05e5420ad5ab59596470e3c909ee203196e`, responded through the packaged CLI, and exited with code 0.
- Earlier Phase 9 smoke runs started the staged daemon and Qt Wallet from fresh isolated data directories and exited cleanly with the same expected genesis and V4.1 network version.

## Limitations and release blockers

- No separate clean Windows machine was available. Dependency closure and local fresh-data smoke tests passed, but installation and execution on a clean Windows image remain required before public release.
- The executable artifacts are unsigned.
- The Stratum Tk GUI was not launched because the available embedded Python lacks tkinter; its scripts compile and bridge logic tests pass.
- The neutral source snapshot copied several historical local distribution directories. It is valid as build input but must not be used as the Phase 10 source release. Phase 10 must create an allowlisted clean repository/source tree.
- The existing development worktree still contains old Git history and ignored runtime files. Phase 10 repository preparation and explicit user approval remain mandatory.

## Acceptance status after Phase 9

```text
MINING_STUDIO_BUILD = PASS_V41_ONEFILE_PORTABLE_DEPENDENCY_AND_PAYLOAD_VERIFY
QT_WALLET_BUILD     = PASS_V41_RELEASE_BUILD_AND_FRESH_DATA_SMOKE
CORE_BUILD          = PASS_V41_RELEASE_BUILD_AND_FRESH_DATA_SMOKE
BINARY_CLEAN        = PASS_UNSIGNED_WITH_SHA256_CLEAN_WINDOWS_PENDING
REPOSITORY_CLEAN    = FAIL_PHASE10_NOT_EXECUTED
PUBLIC_RELEASE_READY = NO_PHASE10_CLEAN_WINDOWS_SIGNING_AND_APPROVAL_PENDING
```

