# BTCN2 V4.1 Mining Studio Phase 3

## Scope

This increment integrates the Core network-discovery RPCs into the existing
Mining Studio controller and WPF dashboard. Consensus, wallet format, SHA-256d
mining, RandomX ticket mining, and existing data-directory locking are unchanged.

## Implemented

- `Status` calls `getnetworkdiscoveryinfo` when the Core RPC is available.
- The network panel reports discovery state, known peer count, and the first
  advertised local endpoint.
- Nodes started by Mining Studio enable optional IPv4 LAN discovery on
  `P2PPort + 1`, using the neutral multicast group `239.255.42.99`.
- Listening-disabled nodes explicitly disable LAN discovery.
- `Create invite` calls `createbootstrapinvite` with a one-hour expiry and
  explicit private-endpoint allowance for local/LAN use; the result is placed
  in the invite field and copied to the clipboard.
- `Import invite` calls `importbootstrapinvite`; Core validates network and
  genesis before adding the resulting endpoints to normal peer discovery.
- Existing manual-peer, mesh, firewall, wallet, and mining actions remain on
  their existing paths.

## Evidence

- PowerShell parser validation passed for both modified scripts on 2026-11-29.
- Controller `Status` smoke test returned the new discovery fields while the
  node was offline, proving the offline response remains JSON-compatible.
- Core RPC and LAN discovery behavior were validated in the Phase 2 report:
  `BTCN2_V41_PHASE2_CORE_DISCOVERY.md`.
- The isolated Windows package completed successfully. One-file executable:
  `dist-phase3-mining-studio-relwithdebinfo-v10/BTCN2-Mining-Studio-V4.exe`
  SHA256 `4F34886B92C8BF6504476ECA79D3B2109E8E0666D6A3A674E28EA8FA35F37A94`.
- The package was built from the LAN-discovery-enabled `RelWithDebInfo` Core
  binary; the older Release binary was rejected because it did not recognize
  `-landiscovery`.
- Controller end-to-end smoke test passed on isolated regtest nodes: node A
  created an invite, node B imported it (`endpoints=9`, `resolved=9`,
  `added=9`, `saved=9`) and connected to A (`B peers=9`). Test nodes were
  stopped gracefully afterwards.
- The packaged WPF launcher was started with an isolated datadir and the
  process reported the expected window title, but the Windows automation
  inventory did not expose that WPF window for safe click-through verification.
  The visible-button test therefore remains pending rather than being claimed
  as passed.
- The v9 OneFile and portable launchers now accept and validate `-DataDir`,
  `-RpcPort`, and `-P2PPort`, allowing an isolated UI test without touching the
  default Mining Studio datadir. Runtime evidence confirmed the WPF process and
  Core child process received the requested `31581/31582` ports and isolated
  `phase3-ui-smoke-v9` datadir. The payload integrity self-check passed.
- A second Windows automation attempt still could not enumerate the responsive
  WPF window, although Windows reported `BTC Native2 | Mining Studio V4` as its
  main window title. The isolated node was stopped gracefully after the test.
- A user-provided screenshot confirmed that the packaged WPF window renders.
  It also exposed mojibake in Unicode punctuation under Windows PowerShell 5.1.
  The v10 packager now writes every staged PowerShell script with a UTF-8 BOM;
  byte-level checks passed for the UI, controller, and launch scripts and the
  embedded payload integrity check returned zero.
- User-performed v10 UI verification passed on 2026-11-29. The visible
  `Start Node` action returned `status=OK`, the visible `Create invite` action
  returned a versioned regtest invite with the expected genesis and expiry,
  and the UI reported `Bootstrap Invite copied to clipboard`.
- Packaged controller and UI scripts passed PowerShell parser validation.

## Phase 3 result

Mining Studio source integration, packaging, controller end-to-end testing,
and visible WPF start/create/copy verification passed. Import behavior was
already verified by the isolated two-node controller test. Phase 3 is complete;
Qt Wallet integration remains Phase 4.
