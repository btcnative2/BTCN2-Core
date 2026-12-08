# BTCN2 Capacity Ticket V3

## Consensus activation

Mainnet activates V3 at height **18,924**. Ticket V1 is required before activation. Ticket V3 is required at and after activation. Ticket V2 is not a mainnet format; it remains restricted to the isolated laboratory regtest profile.

The existing genesis block, blockchain history, emission schedule, and SHA-256d difficulty retarget schedule remain unchanged.

## V3 fields

V3 authorizes:

- version-rolling mask `0x1fffe000`;
- two trailing coinbase extranonce bytes;
- an anchored 16-second timestamp window.

The nominal SHA search capacity changes from `2^36` headers per V1 ticket to `2^68` headers per V3 ticket. This is a protocol search-space bound. It is not a promise that a miner can practically enumerate that space: RandomX ticket production, ASIC throughput, bridge latency, job expiry, stale shares, timestamp handling, and network conditions all affect useful work.

The bridge uses the fixed V3 job domain `BTCN2/RX/CAPACITY/JOB/V3-LAB` for encoding consistency. The name does not make the mainnet format a laboratory-only format; the activation policy determines which ticket version is valid.

## Validation model

The node independently checks the ticket and block. A Stratum share is not a consensus decision. The bridge cannot grant a block reward, bypass ticket verification, lower difficulty, or override the active chain.

V3 should not be described as a guarantee of decentralization, equal mining access, profitability, or resistance to large mining farms or profit-switching pools.
