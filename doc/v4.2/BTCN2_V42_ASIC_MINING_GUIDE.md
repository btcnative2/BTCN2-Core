# BTCN2 V4.2.0 ASIC mining guide

V4.2.0 uses a standalone Stratum V3 bridge. The node supplies the block template and verifies the result. The bridge obtains a RandomX Capacity Ticket through localhost RPC and gives SHA-256 work to one authorized ASIC per bridge process.

## Distributed Windows package

The package includes:

- `Start-Qt-Mainnet.cmd`
- `Start-Stratum-V3.cmd`
- `BTCN2-Qt-V4.2.0.exe`
- `BTCN2-Stratum-V3.exe`

The distributed bridge does not require a separate daemon, CLI, Mining Studio, or Python installation.

## Start the bridge

1. Start the Qt node with `Start-Qt-Mainnet.cmd`.
2. Wait until the node is ready and has peers.
3. Run `Start-Stratum-V3.cmd`.
4. Enter the actual data directory, normally `%LOCALAPPDATA%\\BTCNative2-V4.1`.
5. Enter your own BTCN2 reward address.
6. Set a worker password. The password is used by the bridge and must also be entered on the ASIC.

The bridge uses localhost RPC port `19431` and listens on Stratum TCP port `3333`. On the ASIC, configure:

```text
stratum+tcp://<HOST_LAN_IP>:3333
worker: any-worker-name
password: <the-password-you-entered>
```

Do not expose RPC port 19431 to the LAN or Internet. If port 3333 is exposed beyond a trusted LAN, use a firewall rule and a strong worker password.

## Shares and blocks

An accepted share proves that the ASIC submitted work meeting the bridge share target. It is not an accepted mainnet block. A block is accepted only after the node validates the complete ticket, header, coinbase, and consensus rules and accepts `submitblock`.

The bridge authorizes one ASIC per process. Run separate bridge processes only when each has an independently configured RPC/data path and reward address policy.

## Known limitations

The release record does not verify mainnet ASIC interoperability for this activation. Earlier isolated regtest observations do not prove mainnet compatibility. High stale-share rates may occur while the bridge waits for a new RandomX ticket. Firmware support, version rolling, extranonce handling, and device-specific Stratum behavior remain unverified beyond the tested cases.

## Safe shutdown

Stop the ASIC or disable its pool entry first. Close the Stratum bridge and wait for it to exit. Then close Qt and wait for the node process to finish writing its databases. Do not terminate power while the node is writing chainstate or wallet data.
