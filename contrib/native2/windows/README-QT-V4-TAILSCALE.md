# BTCN2 V4 Qt wallet over Tailscale

This package starts the V4 Qt wallet with an isolated data directory and connects it to the configured Tailscale peer. Install and authenticate Tailscale first, then verify that the peer address and P2P port are reachable.

Do not expose RPC through Tailscale or the public Internet. Tailscale only provides transport; the node still validates blockchain data and must use compatible consensus parameters.
