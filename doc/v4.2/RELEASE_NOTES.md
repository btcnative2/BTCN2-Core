# BTCN2 v4.2.0: mainnet ticket V3 hard fork

Official project release, authorized by the maintainer. Activation height: **18,924**.

Blocks before 18,924 require ticket V1. Blocks at and after 18,924 require ticket V3. Older nodes reject V3 blocks and must upgrade to follow this fork. Genesis, emission and SHA difficulty retarget schedule are retained. This upgrade does not automatically lower difficulty or guarantee recovery of a stalled chain.

V3 authorizes version rolling mask `0x1fffe000`, two trailing coinbase extranonce bytes and an anchored 16-second timestamp window. The job domain remains `BTCN2/RX/CAPACITY/JOB/V3-LAB` for encoding consistency. Nominal SHA search capacity per ticket increases from 2^36 to 2^68, a material change in mining economics. Ticket V2 remains restricted to isolated laboratory regtest.

Qt includes the full node, wallet and embedded Tor, inheriting the December 5 Explorer, Unicode/Tor and sync/audit UI fixes. The standalone Stratum V3 executable calls localhost RPC with cookie authentication; no separate daemon, CLI, Mining Studio or Python installation is required by the distributed package. One authorized ASIC per bridge process.

## Running

Stop the previous node cleanly and keep a wallet backup. Extract the Windows package. Start `Start-Qt-Mainnet.cmd`, wait for chain and RandomX audit synchronization, then run `Start-Stratum-V3.cmd`. Enter the actual data directory, your own BTCN2 reward address and a worker password. The old `BTCNative2-V4.1` data-directory name is retained for continuity. ASIC pool: `stratum+tcp://HOST_LAN_IP:3333`; use the password you entered. RPC is loopback-only on port 19431.

An explicit `--allow-stalled-chain` option permits age-based IBD only at the exact known tip 18,923, hash `0000000000f6ec2cfd4658a2c6473245168fe1b7ffcfeb06b4a36356a106d4ef`, with the audit complete. Other synchronization and network warnings remain blocking.

## Verification and limitations

Windows compilation completed. Functional, activation-boundary, multi-node, reorg, reindex, clean-machine and mainnet ASIC interoperability tests for this activation release: **NOT VERIFIED (skipped at maintainer request)**. Earlier isolated regtest ASIC observations are not evidence of mainnet compatibility. High stale rates while waiting for new RandomX tickets remain a known bridge limitation. Firmware/device compatibility beyond those observations is unverified. Executables are unsigned. This release status does not imply security certification or completed consensus testing.

No wallet, RPC cookie, Tor identity, peer cache, private endpoint or reward address is distributed. SHA-256 manifests accompany assets.
