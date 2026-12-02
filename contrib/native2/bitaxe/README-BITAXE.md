# Bitaxe integration status

BTCN2 V4 requires a RandomX capacity ticket tied to an immutable SHA-256d mining job. Standard Bitcoin Stratum firmware does not understand this ticket format directly, so a trusted bridge or native firmware extension is required.

The bridge must obtain a valid V4 job from the full node, expose only the authorized SHA search space, reject stale or modified jobs, and submit completed blocks back to the node for full validation. This integration remains experimental and must not expose node RPC to miners or the Internet.
