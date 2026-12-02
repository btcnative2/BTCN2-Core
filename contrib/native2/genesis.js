// Reproducible SHA256d genesis block generator for BTC Native2.
// Requires Node.js >=18. No wallet, key material or network access.
'use strict';

const crypto = require('node:crypto');
const assert = require('node:assert/strict');

const ORIGINAL_BITCOIN_GENESIS_HASH = '000000000019d6689c085ae165831e934ff763ae46a2a6c172b3f1b60a8ce26f';
const ORIGINAL_BITCOIN_MERKLE = '4a5e1e4baab89f3a32518a88c31bc87f618f76673e2cc77ab2127b7afdeda33b';
const GENESIS_TEXT = 'BTC Native2 06/Nov/2026 independent fair-launch network';
const GENESIS_TIME = 1793942580;
const GENESIS_BITS = 0x1e01ffff; // Matches the finalized V4 private testnet tip difficulty.
const SCRIPT_PUBKEY = Buffer.from('41' +
  '04678afdb0fe5548271967f1a67130b7105cd6a828e03909a67962e0ea1f61d' +
  'eb649f6bc3f4cef38c4f35504e51ec112de5c384df7ba0b8d578a4c702b6bf11d5f' + 'ac', 'hex');

function sha256d(data) {
  return crypto.createHash('sha256').update(crypto.createHash('sha256').update(data).digest()).digest();
}

function compactSize(num) {
  if (num < 253) return Buffer.from([num]);
  throw new Error('Genesis script is too large');
}

function coinbaseFor(text) {
  const body = Buffer.from(text, 'utf8');
  const push = compactSize(body.length);
  const scriptSig = Buffer.concat([Buffer.from('04ffff001d0104', 'hex'), push, body]);
  const coinValue = Buffer.alloc(8);
  coinValue.writeBigUInt64LE(50n * 100000000n);
  return Buffer.concat([
    Buffer.from('0100000001', 'hex'), Buffer.alloc(32), Buffer.from('ffffffff', 'hex'),
    compactSize(scriptSig.length), scriptSig,
    Buffer.from('ffffffff01', 'hex'), coinValue, compactSize(SCRIPT_PUBKEY.length), SCRIPT_PUBKEY,
    Buffer.alloc(4),
  ]);
}

function hashDisplay(hash) {
  return Buffer.from(hash).reverse().toString('hex');
}

function targetFromBits(bits) {
  const exponent = bits >>> 24;
  const mantissa = BigInt(bits & 0x007fffff);
  assert(!(bits & 0x00800000), 'negative target');
  return exponent <= 3 ? mantissa >> BigInt(8 * (3 - exponent)) : mantissa << BigInt(8 * (exponent - 3));
}

function mine(text, time, bits, firstNonce, lastNonce) {
  const merkleBytes = sha256d(coinbaseFor(text));
  const header = Buffer.alloc(80);
  header.writeInt32LE(1, 0);
  merkleBytes.copy(header, 36);
  header.writeUInt32LE(time, 68);
  header.writeUInt32LE(bits, 72);
  const target = targetFromBits(bits);
  for (let nonce = firstNonce; nonce <= lastNonce; nonce++) {
    header.writeUInt32LE(nonce, 76);
    const blockHash = hashDisplay(sha256d(header));
    if (BigInt('0x' + blockHash) <= target) {
      return {text, time, bits: '0x' + bits.toString(16), nonce,
        genesisHash: blockHash, merkleRoot: hashDisplay(merkleBytes)};
    }
  }
  throw new Error('No valid genesis nonce in requested range');
}

function main() {
  // Independent cross-check: reconstruct the known Bitcoin genesis block first.
  const satoshi = mine('The Times 03/Jan/2009 Chancellor on brink of second bailout for banks',
    1231006505, 0x1d00ffff, 2083236893, 2083236893);
  assert.equal(satoshi.genesisHash, ORIGINAL_BITCOIN_GENESIS_HASH);
  assert.equal(satoshi.merkleRoot, ORIGINAL_BITCOIN_MERKLE);

  const native2 = mine(GENESIS_TEXT, GENESIS_TIME, GENESIS_BITS, 0, 10000000);
  process.stdout.write(JSON.stringify({originalGenesisVerified: true, native2}, null, 2) + '\n');
}

if (require.main === module) main();
module.exports = {coinbaseFor, mine, targetFromBits, GENESIS_TEXT, GENESIS_TIME, GENESIS_BITS};
