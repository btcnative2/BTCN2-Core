# BTCN2 First Node Guide

## First node of a new isolated test network

1. Start Core with the explicitly selected isolated test network and a new data directory.
2. Confirm network name and genesis before mining.
3. Enable the P2P listener.
4. Configure or discover a candidate P2P endpoint.
5. Verify inbound reachability when possible.
6. Create an invite only for valid endpoints.
7. Share the invite out of band.
8. Wait for later nodes to connect and exchange addresses.

No developer account or special consensus role is involved.

## Fresh DNA private test-network installation

When bundled Tor is available, a fresh V4.1 node can use the community Onion bootstrap fallback without importing an invite. The fallback is used only when no explicit `-addnode` or `-connect` value exists. The node still verifies the network genesis and every header, block, transaction and capacity ticket normally.

Use `-btcn2autobootstrap=0` to disable the fallback. An invite or manually configured peer remains the recovery path if the community endpoint is offline. This first release has one community Onion bootstrap endpoint, so additional independent volunteer endpoints are needed to remove that availability risk.

## Existing mainnet with no known peers

No peers does not mean the blockchain is new. Do not delete chainstate, create a new genesis or reset the data directory. Import a compatible invite or configure a known peer, then let normal validation select the valid chain.

## Isolated mining warning

Mining while disconnected can create a partitioned branch that loses when connectivity returns. Mining Studio must show the network state, block height and peer count, then require explicit confirmation before isolated mining. It must not report network-wide success while isolated.

## Becoming a bootstrap node

A full node may create an invite when it has a valid listener endpoint. It is marked `BOOTSTRAP_READY` only after inbound reachability evidence exists. Being a bootstrap node changes neither rewards nor consensus authority.

For a Tor node, keep the same data directory to retain its stable v3 Onion identity. Back up the data directory securely; never publish `onion_v3_private_key`.

## CGNAT

A CGNAT node can connect outbound, synchronize, transact and mine. It normally remains `OUTBOUND_ONLY` and can join through another invite, but it should not advertise an unreachable endpoint.
