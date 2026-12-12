# V0.9.6 Build 001 preview: Core source and binary provenance

This document distinguishes the tested local Build 001 package from the earlier public V0.9.6 preview release. Build 001 is a preview, not a stable release.

## Source lineage

- Public stable Core `v4.2.2` and `main` start at `644c8ef`.
- The public `v4.2.2-web-v0.9.6-preview.1` tag points to `edca919`. Its archive identifies that commit and contains a Web runtime without a build number. It is **not** the local Build 001 package described below.
- The Windows Build 001 package was assembled from the revision worktree after the Qt Version + Build Revision changes. The CMake build records that worktree as its source, and the Qt source file predates the compiled binary. Those changes were committed as `a386b0a` shortly after compilation. This identifies the matching committed Core code, but does not establish a reproducible byte-for-byte build from a clean checkout.
- Commit `bcbf22c` added Linux build and Stratum support after the Windows binary was built. It did not alter compiled Core C++ source. Later cleanup commits changed Markdown only.

## Local Build 001 Windows package

The local package is named `BTCN2-V4.2.2-Web0.9.6-B001-Preview-Windows-x64`. Its binaries match the corresponding revision build output. SHA-256:

| File | SHA-256 |
| --- | --- |
| `btcnative2-qt.exe` | `2e9c050bb4ad0d5eedd38986d6d5144d6fa0621a51bf5b3d7fede14a4af011e1` |
| `btcnative2d.exe` | `4b0f22cb70661f1de4c8b4335bdecc930e3285a8c8f4876452fc3cb925e074aa` |
| `bitcoin-cli.exe` | `cec936c375ef60efa1a88a86e3c6b3778e10021a86d8f313fff7cf7442d2804a` |

Qt embeds Web `0.9.6` Build `1`. The separate local Web runtime has a provisioned publisher public key. A signed Build 002 package was checked locally; no stable V0.9.6 Web release or Build 001 to Build 002 update is claimed here. The Qt updater only selects a newer compatible **stable** Web release after verifying its signature, checksum and identity.

Source changes after the Build 001 binary, test scope, and Web runtime provenance are tracked in the [Web repository](https://github.com/btcnative2/BTCN2-Web). Preserve the existing binary hashes when making documentation-only changes. Do not use the older preview tag as a Build 001 source reference.
