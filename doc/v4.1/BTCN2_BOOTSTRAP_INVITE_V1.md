# BTCN2 Bootstrap Invite Protocol V1

## Transport form

The human transport form is:

`btcn2-bootstrap-v1:<base64url-json>`

Base64URL is encoding only. It does not authenticate the sender or make the endpoint trustworthy.

## Payload

```json
{
  "version": 1,
  "network": "BTCN2-mainnet",
  "genesis": "<64 lowercase hex characters>",
  "endpoints": ["198.51.100.10:19432", "[2001:db8::10]:19432"],
  "created_at": 0,
  "expires_at": 0
}
```

Runtime chain parameters supply the actual network identifier, genesis hash and default P2P port. Examples use documentation-only addresses and must not become defaults.

## Limits

- Decoded JSON: at most 4096 bytes.
- Endpoints: 1 to 32.
- Endpoint text: at most 255 bytes each.
- Version: exactly `1`.
- Timestamps: non-negative signed 64-bit Unix seconds.
- `expires_at = 0`: no declared expiry.
- Unknown top-level fields: reject in V1 to avoid ambiguous interpretation.

## Validation

Import fails atomically when any condition is invalid:

- malformed prefix, Base64URL or UTF-8/JSON;
- duplicate JSON keys;
- unsupported version;
- wrong network or genesis;
- empty or excessive endpoint list;
- invalid host, bracket, port or hostname syntax;
- expired invite or expiry earlier than creation;
- duplicate normalized endpoints;
- forbidden endpoint class without explicit local-use approval.

The parser never invokes a shell, opens a file named by the payload, or interprets an endpoint as an RPC address.

## Privacy

Export warns that an invite can reveal the node's IP address and P2P port. The payload never contains wallet keys, seed phrases, RPC credentials, tokens, local paths, usernames or device identifiers.

## Trust model

Importing an invite permits a connection attempt only. The peer receives no consensus privilege. Normal handshake, network identity, genesis compatibility, header/block validation, misbehavior handling and address-relay limits remain mandatory.
