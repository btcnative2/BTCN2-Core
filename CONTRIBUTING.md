# Contributing to BTCN2 Core V4.2

BTCN2 Core V4.2 is an independent, Bitcoin Core-derived project focused on one existing mainnet, Capacity Ticket V3, SHA-256d mining, RandomX verification, and decentralized peer discovery. Contributions are welcome for code, tests, documentation, translations, packaging, and independent network testing.

Use the [BTCN2 Core repository](https://github.com/btcnative2/BTCN2-Core) for project-specific changes. Do not include wallets, blockchain data, `peers.dat`, logs, credentials, private keys, build caches, or personal machine/network details in commits, issues, pull requests, or release assets.

## Before starting

- Read the [README](README.md), the [V4.2 documentation index](doc/README.md), and the [V4.2 verification status](doc/v4.2/BTCN2_V42_VERIFICATION_STATUS.md).
- Create a separate build directory and a separate data directory. Never use an active V4.2 mainnet wallet or blockchain directory for tests.
- Treat the V4.2 mainnet activation at height 18,924 as an established consensus boundary. Any further consensus change requires a separately approved proposal.
- For network work, understand [Network Discovery](doc/v4.1/BTCN2_NETWORK_DISCOVERY.md), [Peer Exchange](doc/v4.1/BTCN2_PEER_EXCHANGE.md), and [Bootstrap Invite V1](doc/v4.1/BTCN2_BOOTSTRAP_INVITE_V1.md). These V4.1 documents are retained historical references.
- Do not add developer-owned bootstrap servers, personal IP addresses, personal hostnames, Tailscale identifiers, credentials, or hidden endpoints to source or tests.

## Report a bug or propose a change

Search [existing issues](https://github.com/btcnative2/BTCN2-Core/issues) first. Include:

- affected version or commit;
- operating system and build configuration;
- network mode and relevant command-line options, without secrets;
- steps to reproduce;
- expected and observed behavior;
- local block/header heights and sanitized log lines for synchronization issues;
- a minimal test case or reproducer when practical.

Remove RPC credentials, wallet names, addresses, private endpoints, public IPs, Tor identity data, and other personal information before sharing logs or screenshots. Bootstrap Invites can reveal peer addresses; never publish one unless every endpoint owner has agreed.

Discuss changes to consensus, block/transaction serialization, address formats, wallet compatibility, chain parameters, or the P2P protocol in an issue before implementing them. Network discovery improvements must not silently alter consensus or reset mainnet.

## Development workflow

1. Create a focused branch from `main`, or work from a fork.
2. Make the smallest change that solves the issue and preserve existing Core/AddrMan behavior where possible.
3. Add or update unit, functional, or integration tests for behavior that changes.
4. Run the relevant checks locally and record exact commands and results.
5. Review the diff for personal data, secrets, generated files, build paths, and accidental consensus changes.
6. Open a pull request against `main` with a clear summary, test evidence, compatibility impact, and any known limitations.

Do not force-push shared branches, delete repositories, publish releases, change repository visibility, or upload binaries from an automated contribution workflow. Release and repository administration require explicit maintainer approval.

## Network discovery contributions

Network discovery must remain operator-controlled and honest about its limits:

- A new node cannot discover the Internet from zero without an initial valid path such as a Bootstrap Invite, configured peer, Tor bootstrap path, or LAN discovery.
- Bootstrap nodes have no consensus authority, reward privilege, checkpoint authority, or validation bypass.
- Imported peers must be validated against the configured network and genesis before use.
- Peer Exchange and persistent peer storage must not trust an address for consensus.
- LAN discovery must remain limited to local use and must retain abuse/rate-limit protections.
- Tor, VPN, Tailscale, DHT, and other overlays are optional connection methods, not consensus dependencies.

When changing discovery, test restart recovery, malformed invites, wrong network/genesis, duplicate endpoints, private/loopback policy, IPv4/IPv6 behavior, peer flooding, and recovery after the original bootstrap endpoint is offline.

## Build and test

For Windows source builds, install Visual Studio 2022 C++ build tools, CMake 3.22+, and vcpkg. Set `VCPKG_ROOT` and use an isolated build directory:

```powershell
cmake --preset vs2022-static -B build-v42
cmake --build build-v42 --config Release --target btcnative2d bitcoin-cli bitcoin-wallet btcnative2-qt
```

Use the project test guides for [unit tests](src/test/README.md) and [functional tests](test/README.md). At minimum, run the tests relevant to the changed subsystem. Discovery or consensus-adjacent changes should also run the focused Bootstrap Invite/LAN tests and the applicable regtest topology tests.

Follow the [release privacy baseline](doc/v4.1/BTCN2_RELEASE_PRIVACY.md) for identity, metadata, nested payloads and publication checks. Keep detailed audit evidence outside the repository. Read the [V4.2 ASIC guide](doc/v4.2/BTCN2_V42_ASIC_MINING_GUIDE.md) before changing the standalone Stratum V3 bridge.

Before submitting a release-related change, verify:

- no consensus fingerprint or genesis change;
- no personal path, IP, hostname, credential, wallet, or peer-state leakage;
- no PDB, build cache, runtime data, or old release binary in the package;
- all packaged dependencies are present;
- SHA-256 manifests are regenerated when artifacts change;
- the Qt wallet and Stratum V3 bridge use the same Core network data rather than separate consensus or peer managers.

Do not claim IPv4, IPv6, NAT, CGNAT, Internet discovery, clean-Windows, or soak-test success without evidence from that environment. Record unavailable environments as pending or blocked.

## Security reports

Do not publish exploitable vulnerability details, wallet keys, credentials, private endpoints, or sensitive logs in public issues or pull requests. Contact a BTCN2 Core maintainer privately with enough sanitized detail to reproduce the issue. Do not upload confidential data to third-party scanning services.

## License and attribution

BTCN2 Core is distributed under the [MIT license](COPYING) and retains applicable copyright notices and attribution from [Bitcoin Core](https://github.com/bitcoin/bitcoin). Contributions must preserve those notices and must not remove valid upstream attribution.
