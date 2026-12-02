# V4 automatic node and mesh operation

Mining Studio can start the bundled full node when the application opens and can register a background node start for the current Windows account. Automatic node startup does not automatically start mining.

Mesh discovery is optional. Configure the Headscale-compatible server, enrollment service, and per-device credentials before distribution. RPC must remain bound to localhost. Only the P2P port should be exposed through the mesh or public firewall.

Every participant must use the same network, genesis block, consensus rules, and compatible software version. A mesh address improves reachability but does not replace blockchain validation or bootstrap peer configuration.
