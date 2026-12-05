# BTCN2 release privacy baseline

This baseline applies to future source commits, build outputs, documentation and
GitHub releases. Maintainers must explicitly authorize publication. A passing
string scan alone does not prove anonymity or erase copies of earlier releases.

## Source and identity

- Use the project-controlled GitHub account for pushing source and uploading
  assets. Verify the actual authenticated account before each publication;
  changing a commit author does not change the GitHub asset uploader.
- Use commit author/committer `BTC Native2 Contributors`, project email
  `btcnative2@gmail.com` and UTC commit timestamps.
- Review the complete diff and tracked snapshot for personal names, accounts,
  emails, hostnames, workstation/workspace paths, public or private endpoints,
  tailnet identifiers, credentials and keys. Keep local deny lists outside the
  source tree; never publish the identifiers being removed in an audit report.
- Classify upstream copyright/license notices, translation/GeoIP databases and
  synthetic test fixtures separately. Keep valid Bitcoin Core and third-party
  attribution and the MIT license. Unicode test strings describe test inputs,
  not the developer's identity or location.
- Use generic paths and reserved example endpoints in public instructions.
  Bootstrap endpoints must be explicitly approved public services, not copied
  automatically from a developer's running node or address database.

## Build and package

- Build the reviewed source in an isolated directory. Record the exact source
  commit and build mode. Rebuild all shipped Core executables after changes to
  shared code; keep Qt/Studio/Background packages consistent with that source.
- Package application/dependency files from an explicit release staging folder.
  Never package a live datadir, an extraction cache, a developer's Downloads
  directory or an arbitrary workspace snapshot.
- Exclude wallets, chainstate, block files, `peers.dat`, `.cookie`, `debug.log`,
  RPC credentials, private configuration, Tor identity keys, machine-specific
  settings, PDB/ILK files, internal audits and benchmark reports.
- Inspect EXE/DLL debug directories and version information, .NET bundles and
  embedded archives/resources, PDF metadata, ZIP entry names/timestamps and
  image metadata. Scan both UTF-8/ASCII and UTF-16 strings. Review the final
  packaged artifacts, not only their uncompressed staging copies.
- Inspect nested archives and compressed .NET bundle entries. Verify embedded
  payloads against the reviewed portable package. Do not treat an unexamined
  executable overlay or compressed resource as a passing scan.
- Preserve the approved English Whitepaper V1.0 byte-for-byte unless a separate
  document replacement is authorized. Preserve all required dependency licenses.

## Verification before publication

1. Verify genesis, consensus parameters, monetary rules, algorithms and wallet
   compatibility against the approved baseline. Stop for unexpected differences.
2. Run targeted source/runtime tests, including normal startup with automatic Tor
   enabled; testing with Tor disabled does not verify extraction/startup.
3. Scan source, history added by this release, archive entries and binary/document
   metadata. Classify every finding and document scanner limitations locally.
4. Keep detailed audit evidence private and outside source/release assets. Publish
   only a sanitized summary with no removed personal identifiers or local paths.
5. Generate internal package manifests and a release-wide SHA-256 manifest after
   all files are finalized. Verify every archive entry and embedded payload.
6. Check the destination repository, visibility, remote HEAD and authenticated
   uploader again. Use an ordinary fast-forward push for maintenance updates;
   history rewrites, deletions and visibility changes require separate approval.
7. Upload a draft release first. Compare every remote asset digest and uploader
   with the local manifest before publishing. Retain a local recovery copy.
8. Re-fetch the published source/tag and release metadata. Verify the source tree,
   neutral commit identity, asset hashes, uploader and unchanged visibility.

Record unavailable checks as **NOT VERIFIED**, rather than silently passing them.
Unsigned binaries, clean-machine coverage and external-network/soak-test limits
must remain explicit in release notes.
