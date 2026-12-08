# BTCN2 V4.2.0 verification status

This page separates what was inspected from what was tested. Release publication is not a security certification.

## Source inspection

The release source was inspected for mainnet parameters, the height-gated ticket policy, V3 ticket encoding and validation, RPC fields, the Qt client, the standalone bridge, synchronization/audit reporting, wallet loading paths, launch scripts, and build configuration.

## Compilation and assets

The Windows Qt/full-node executable, standalone Stratum V3 executable, source archive, release notes, checksums, and Windows package are included in the official release. The binaries are unsigned; verify the published SHA-256 manifest.

## Historical and isolated testing

Historical V4.1 reports and isolated DNA regtest reports remain in `doc/v4.1`. They document their own release and environment. They do not certify the V4.2 mainnet activation or ASIC compatibility.

## V4.2 scenarios not verified in the release record

- activation-boundary consensus tests;
- multi-node mainnet fork-following tests;
- reorg and reindex testing for the activation;
- clean-machine installation and long-duration soak testing;
- mainnet ASIC interoperability;
- independent security or consensus review.

Known bridge limitations include stale shares while waiting for fresh RandomX tickets. Firmware and device compatibility beyond the recorded observations is unverified.

## Reporting a result

Include the exact release, network, height, best block hash, relevant RPC output, ASIC model and firmware, and redacted logs. Do not turn a share count, a regtest block, a header tip, or a local chain into a mainnet compatibility claim.
