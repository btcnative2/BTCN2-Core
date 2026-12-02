# BTCN2 Peer Exchange

BTCN2 V4.1 uses the existing Bitcoin Core peer exchange rather than a new wire protocol.

## Join flow

1. Node B validates an invite from node A.
2. Core schedules a normal outbound connection to A.
3. Both nodes complete `version`/`verack` and negotiate `sendaddrv2` where supported.
4. Existing `getaddr`, `addr` and `addrv2` logic exchanges rate-limited addresses.
5. Valid addresses enter AddrMan.
6. AddrMan selects diverse outbound candidates.
7. `peers.dat` persists learned state for restart.

Node C can learn B and other peers. After sufficient exchange, A may go offline without making A a permanent dependency. A new node D can join through B or C using a newly exported invite.

## Compatibility

V4.1 adds no mandatory P2P messages. V4 peers continue to participate in ordinary address exchange and blockchain relay. V4 does not understand the out-of-band invite string, which is acceptable because invite parsing is local to V4.1.

## Safety controls retained

- address relay rate limiting;
- routability and service checks;
- AddrMan grouping and diversity;
- duplicate handling;
- connection limits and backoff;
- discouragement/ban behavior;
- full transaction, block and consensus validation.

## Manual peers

Removing a manual peer removes it from the manual `addnode` set. It does not promise permanent deletion of a learned network address from AddrMan. The UI must describe this distinction accurately.
