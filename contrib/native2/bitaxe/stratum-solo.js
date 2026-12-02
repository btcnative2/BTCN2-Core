#!/usr/bin/env node
// BTC Native2 experimental, walletless Stratum V1 SOLO adapter.
// Each authorized Native2 address receives the full block reward directly.
// Requires Node.js >= 18. No external packages or private keys.
'use strict';

const crypto = require('node:crypto');
const fs = require('node:fs');
const http = require('node:http');
const net = require('node:net');
const path = require('node:path');

const DIFF1 = 0xffffn << 208n;
const VERSION_MASK = 0x1fffe000;
const MIN_ASIC_NETWORK_DIFFICULTY = 1024;
const MIN_ASIC_SHARE_DIFFICULTY = 128;
const sha256d = (data) => crypto.createHash('sha256').update(crypto.createHash('sha256').update(data).digest()).digest();
const hashDisplay = (data) => Buffer.from(data).reverse().toString('hex');
const hexBytes = (s, len) => typeof s === 'string' && /^[\da-f]+$/i.test(s) && s.length === len * 2;

function varint(n) {
  if (!Number.isSafeInteger(n) || n < 0) throw new Error('Invalid varint');
  if (n < 0xfd) return Buffer.from([n]);
  if (n <= 0xffff) { const b = Buffer.alloc(3); b[0] = 0xfd; b.writeUInt16LE(n, 1); return b; }
  const b = Buffer.alloc(5); b[0] = 0xfe; b.writeUInt32LE(n, 1); return b;
}
function scriptPush(buf) {
  if (buf.length <= 75) return Buffer.concat([Buffer.from([buf.length]), buf]);
  if (buf.length <= 255) return Buffer.concat([Buffer.from([0x4c, buf.length]), buf]);
  throw new Error('scriptPush too large');
}
function heightScript(height) {
  if (!Number.isSafeInteger(height) || height < 1) throw new Error('Invalid block height');
  if (height <= 16) return Buffer.from([0x50 + height]);
  const encoded = [];
  let h = height;
  while (h > 0) { encoded.push(h & 0xff); h = Math.floor(h / 256); }
  if (encoded[encoded.length - 1] & 0x80) encoded.push(0);
  return scriptPush(Buffer.from(encoded));
}
function bitsTarget(bits) {
  if (!hexBytes(bits, 4)) throw new Error('Invalid target bits');
  const n = Number.parseInt(bits, 16);
  if ((n & 0x00800000) || !(n & 0x007fffff)) throw new Error('Invalid target bits');
  const exponent = n >>> 24;
  if (exponent > 32) throw new Error('Target bits overflow');
  const mantissa = BigInt(n & 0x007fffff);
  return exponent <= 3 ? mantissa >> BigInt(8 * (3 - exponent)) : mantissa << BigInt(8 * (exponent - 3));
}
function difficultyTarget(difficulty) {
  // Use decimal fixed point to keep sub-1 difficulty precise on the initial chain.
  const [whole, fraction] = difficulty.toFixed(12).split('.');
  const scaled = BigInt(whole) * 1_000_000_000_000n + BigInt(fraction);
  return DIFF1 * 1_000_000_000_000n / scaled;
}
function uint32LE(n) { const b = Buffer.alloc(4); b.writeUInt32LE(n >>> 0); return b; }

function merkleBranch(transactions) {
  let layer = [Buffer.alloc(32), ...transactions.map((tx) => Buffer.from(tx.txid, 'hex').reverse())];
  const result = [];
  while (layer.length > 1) {
    if (layer.length % 2) layer.push(layer[layer.length - 1]);
    result.push(layer[1]);
    const next = [];
    for (let i = 0; i < layer.length; i += 2) next.push(sha256d(Buffer.concat([layer[i], layer[i + 1]])));
    layer = next;
  }
  return result;
}

function buildJob(template, addressScript, extranonce1, jobId) {
  const script = Buffer.from(addressScript, 'hex');
  if (!script.length || !hexBytes(addressScript, script.length)) throw new Error('Invalid payout script');
  const prefix = Buffer.concat([heightScript(template.height), scriptPush(Buffer.from('N2', 'ascii'))]);
  // Script contains one eight-byte push: extranonce1 (4) + extranonce2 (4).
  const scriptSize = prefix.length + 1 + 8;
  if (scriptSize > 100) throw new Error('Coinbase script exceeds 100 bytes');
  const commitment = template.default_witness_commitment;
  const outputs = [Buffer.concat([Buffer.alloc(8), varint(script.length), script])];
  outputs[0].writeBigUInt64LE(BigInt(template.coinbasevalue), 0);
  if (commitment) {
    const out = Buffer.from(commitment, 'hex');
    if (!hexBytes(commitment, out.length)) throw new Error('Invalid witness commitment');
    outputs.push(Buffer.concat([Buffer.alloc(8), varint(out.length), out]));
  }
  const coinb1 = Buffer.concat([
    uint32LE(2), Buffer.from([1]), Buffer.alloc(32), Buffer.from('ffffffff', 'hex'),
    varint(scriptSize), prefix, Buffer.from([8]),
  ]);
  const coinb2 = Buffer.concat([Buffer.from('ffffffff', 'hex'), varint(outputs.length),
    ...outputs, Buffer.alloc(4)]);
  const branches = merkleBranch(template.transactions);
  const ntime = Math.max(template.mintime, template.curtime) >>> 0;
  // Standard Stratum prevhash is 4-byte word-swapped from the displayed hash.
  const prevhash = Buffer.from(template.previousblockhash, 'hex').swap32().toString('hex');
  return {
    id: jobId, template, coinb1, coinb2, branches, ntime,
    notify: [jobId, prevhash, coinb1.toString('hex'), coinb2.toString('hex'),
      branches.map((h) => h.toString('hex')),
      (template.version >>> 0).toString(16).padStart(8, '0'), template.bits,
      ntime.toString(16).padStart(8, '0'), true],
  };
}

function reconstruct(job, extranonce1, extranonce2, ntime, nonce, rolledBits, negotiatedMask) {
  const en2 = Buffer.from(extranonce2, 'hex');
  const stripped = Buffer.concat([job.coinb1, extranonce1, en2, job.coinb2]);
  let merkle = sha256d(stripped);
  for (const branch of job.branches) merkle = sha256d(Buffer.concat([merkle, branch]));
  const template = job.template;
  const version = rolledBits === null ? (template.version >>> 0)
    : (((template.version >>> 0) & ~negotiatedMask) | (rolledBits & negotiatedMask)) >>> 0;
  const header = Buffer.concat([
    uint32LE(version), Buffer.from(template.previousblockhash, 'hex').reverse(),
    merkle, uint32LE(ntime), uint32LE(Number.parseInt(template.bits, 16)), uint32LE(nonce),
  ]);
  let coinbase = stripped;
  if (template.default_witness_commitment) {
    // Stratum hashes stripped coinbase TXID. On submission include the witness
    // reserved value, matching Bitcoin Core's default_witness_commitment.
    coinbase = Buffer.concat([stripped.subarray(0, 4), Buffer.from('0001', 'hex'),
      stripped.subarray(4, -4), Buffer.from('0120', 'hex'), Buffer.alloc(32),
      stripped.subarray(-4)]);
  }
  const txData = template.transactions.map((tx) => Buffer.from(tx.data, 'hex'));
  const block = Buffer.concat([header, varint(1 + txData.length), coinbase, ...txData]);
  return {hash: hashDisplay(sha256d(header)), block: block.toString('hex'), header, version};
}

class Rpc {
  constructor(options) { this.options = options; this.id = 0; }
  async call(method, params = []) {
    const {dataDir, rpcPort, rpcHost = '127.0.0.1'} = this.options;
    const cookie = fs.readFileSync(path.join(dataDir, '.cookie'), 'utf8').trim();
    return new Promise((resolve, reject) => {
      const body = JSON.stringify({jsonrpc: '1.0', id: ++this.id, method, params});
      const req = http.request({host: rpcHost, port: rpcPort, method: 'POST', path: '/', timeout: 10000,
        headers: {'Authorization': `Basic ${Buffer.from(cookie).toString('base64')}`,
          'Content-Type': 'application/json', 'Content-Length': Buffer.byteLength(body)}}, (res) => {
        let raw = '';
        res.setEncoding('utf8');
        res.on('data', (c) => { raw += c; if (raw.length > 16 * 1024 * 1024) res.destroy(new Error('RPC response too large')); });
        res.on('error', reject);
        res.on('end', () => {
          try {
            const msg = JSON.parse(raw);
            if (msg.error) reject(new Error(`RPC ${method}: ${msg.error.message}`));
            else if (res.statusCode !== 200) reject(new Error(`RPC ${method}: HTTP ${res.statusCode}`));
            else resolve(msg.result);
          } catch (err) { reject(err); }
        });
      });
      req.on('timeout', () => req.destroy(new Error(`RPC ${method}: timed out`)));
      req.on('error', reject);
      req.end(body);
    });
  }
}

class SoloGateway {
  constructor(options, rpc = new Rpc(options), log = console.log) {
    this.options = options; this.rpc = rpc; this.log = log;
    this.clients = new Set(); this.template = null; this.templateKey = null;
    this.addressScripts = new Map(); this.sequence = 0; this.workerSequence = 0;
    this.refreshing = null; this.timer = null; this.server = null;
  }
  send(client, message) { if (!client.socket.destroyed) client.socket.write(`${JSON.stringify(message)}\n`); }
  reply(client, id, result, error = null) { this.send(client, {id, result, error}); }
  notify(client, method, params) { this.send(client, {id: null, method, params}); }

  async start() {
    this.server = net.createServer((socket) => this.attach(socket));
    await new Promise((resolve, reject) => {
      this.server.once('error', reject);
      this.server.listen(this.options.port, this.options.host, resolve);
    });
    this.log(`Native2 SOLO Stratum V1 listening ${this.options.host}:${this.options.port}`);
    try { await this.refresh(); }
    catch (err) {
      if (err.code === 'UNSAFE_ASIC_DIFFICULTY') { await this.stop(); throw err; }
      this.log(`Template unavailable: ${err.message}`);
    }
    this.timer = setInterval(() => this.refresh().catch((err) => this.log(`Template unavailable: ${err.message}`)),
      this.options.pollSeconds * 1000);
  }
  async stop() {
    if (this.timer) clearInterval(this.timer);
    for (const client of this.clients) client.socket.destroy();
    if (this.server) await new Promise((resolve) => this.server.close(resolve));
  }
  attach(socket) {
    if (this.clients.size >= 32) { socket.destroy(); return; }
    socket.setNoDelay(true); socket.setTimeout(120000);
    const client = {socket, buffer: '', subscribed: false, authorized: false,
      address: '', extranonce1: uint32LE(++this.workerSequence), job: null,
      seen: new Set(), mask: 0, pending: Promise.resolve()};
    this.clients.add(client);
    socket.on('data', (bytes) => {
      client.buffer += bytes.toString('utf8');
      if (client.buffer.length > 16384) { socket.destroy(); return; }
      let i;
      while ((i = client.buffer.indexOf('\n')) >= 0) {
        const line = client.buffer.slice(0, i).trim();
        client.buffer = client.buffer.slice(i + 1);
        if (!line) continue;
        let message;
        try { message = JSON.parse(line); }
        catch { socket.destroy(); return; }
        // Process commands in TCP order, including asynchronous RPC authorization.
        client.pending = client.pending.then(() => this.dispatch(client, message)).catch((err) => {
          this.log(`Stratum request error: ${err.message}`);
          this.reply(client, message.id ?? null, null, [20, err.message, null]);
        });
      }
    });
    socket.on('timeout', () => socket.destroy());
    socket.on('error', () => {});
    socket.on('close', () => this.clients.delete(client));
  }
  async dispatch(client, msg) {
    const p = Array.isArray(msg.params) ? msg.params : [];
    const id = msg.id ?? null;
    switch (msg.method) {
      case 'mining.configure': {
        const wantsRolling = Array.isArray(p[0]) && p[0].includes('version-rolling');
        const requested = p[1] && p[1]['version-rolling.mask'];
        if (wantsRolling && requested !== undefined && !hexBytes(requested, 4)) {
          this.reply(client, id, null, [20, 'Invalid version-rolling mask', null]); break;
        }
        const mask = wantsRolling ? (VERSION_MASK & (requested ? Number.parseInt(requested, 16) : VERSION_MASK)) : 0;
        client.mask = mask;
        const result = {'version-rolling': Boolean(mask)};
        if (mask) result['version-rolling.mask'] = mask.toString(16).padStart(8, '0');
        this.reply(client, id, result); break;
      }
      case 'mining.subscribe':
        client.subscribed = true;
        this.reply(client, id, [[['mining.set_difficulty', 'n2'], ['mining.notify', 'n2']],
          client.extranonce1.toString('hex'), 4]);
        if (client.authorized) await this.sendJob(client);
        break;
      case 'mining.authorize': {
        const username = String(p[0] || '');
        const address = username.split('.')[0];
        if (!/^[a-zA-Z0-9]{12,100}$/.test(address)) {
          this.reply(client, id, false, [20, 'Use a Native2 payout address', null]); break;
        }
        let script = this.addressScripts.get(address);
        if (!script) {
          const result = await this.rpc.call('validateaddress', [address]);
          if (!result.isvalid || !result.scriptPubKey) {
            this.reply(client, id, false, [20, 'Invalid Native2 payout address', null]); break;
          }
          script = result.scriptPubKey;
          this.addressScripts.set(address, script);
        }
        client.address = address; client.username = username; client.authorized = true; client.script = script;
        this.reply(client, id, true);
        if (client.subscribed) await this.sendJob(client);
        break;
      }
      case 'mining.extranonce.subscribe':
        this.reply(client, id, true); break;
      case 'mining.suggest_difficulty':
        // The gateway owns share difficulty; do not claim to honor requests.
        this.reply(client, id, false); break;
      case 'mining.submit':
        await this.submit(client, id, p); break;
      default: this.reply(client, id, null, [20, 'Unsupported method', null]);
    }
  }
  async sendJob(client) {
    if (!this.template || !client.authorized || !client.subscribed) return;
    const id = (++this.sequence).toString(16).padStart(8, '0');
    client.job = buildJob(this.template, client.script, client.extranonce1, id);
    client.seen.clear();
    // A network-valid block must also satisfy the advertised share target.
    // Otherwise firmware may withhold it when the chain starts very easy.
    client.shareDifficulty = Math.min(this.options.shareDifficulty,
      Number(DIFF1) / Number(bitsTarget(this.template.bits)));
    this.notify(client, 'mining.set_difficulty', [client.shareDifficulty]);
    this.notify(client, 'mining.notify', client.job.notify);
  }
  async refresh() {
    if (this.refreshing) return this.refreshing;
    this.refreshing = (async () => {
      const tpl = await this.rpc.call('getblocktemplate', [{rules: ['segwit']}]);
      const networkDifficulty = Number(DIFF1) / Number(bitsTarget(tpl.bits));
      if (!this.options.allowLowDifficulty &&
          (networkDifficulty < MIN_ASIC_NETWORK_DIFFICULTY ||
           this.options.shareDifficulty < MIN_ASIC_SHARE_DIFFICULTY)) {
        // Advertising tiny share difficulty to Bitaxe can overwhelm a Stratum
        // server with millions of shares/second on the original test chain.
        this.template = null;
        const err = new Error(`Unsafe Bitaxe mining: network difficulty ${networkDifficulty} ` +
          `and configured share difficulty ${this.options.shareDifficulty}. ` +
          `Use a Bitaxe-ready chain (network difficulty >= ${MIN_ASIC_NETWORK_DIFFICULTY}, ` +
          `share difficulty >= ${MIN_ASIC_SHARE_DIFFICULTY}), ` +
          'or --allow-low-difficulty true for isolated CPU tests only.');
        err.code = 'UNSAFE_ASIC_DIFFICULTY';
        throw err;
      }
      const identity = `${tpl.previousblockhash}:${tpl.bits}:${tpl.version}:${tpl.coinbasevalue}:${tpl.mintime}:` +
        tpl.transactions.map((tx) => tx.txid).join(',');
      if (identity !== this.templateKey) {
        this.template = tpl; this.templateKey = identity;
        this.log(`New mining template: height=${tpl.height}, bits=${tpl.bits}, tx=${tpl.transactions.length}`);
        await Promise.all([...this.clients].map((client) => this.sendJob(client)));
      }
    })();
    try { await this.refreshing; } finally { this.refreshing = null; }
  }
  async submit(client, id, p) {
    if (!client.authorized || !client.job || p[0] !== client.username ||
      p[1] !== client.job.id || !hexBytes(p[2], 4) || !hexBytes(p[3], 4) || !hexBytes(p[4], 4) ||
      (p[5] !== undefined && (!hexBytes(p[5], 4) || !client.mask))) {
      this.reply(client, id, false, [21, 'Unauthorized, stale, or malformed share', null]); return;
    }
    const template = client.job.template;
    if (p[5] !== undefined && (Number.parseInt(p[5], 16) & ~client.mask) !== 0) {
      this.reply(client, id, false, [20, 'Version bits exceed negotiated mask', null]); return;
    }
    const ntime = Number.parseInt(p[3], 16);
    if (ntime < template.mintime || ntime > Math.floor(Date.now() / 1000) + 7200) {
      this.reply(client, id, false, [20, 'Invalid ntime', null]); return;
    }
    const key = p.slice(1).join(':');
    if (client.seen.has(key)) { this.reply(client, id, false, [22, 'Duplicate share', null]); return; }
    if (client.seen.size >= 10000) client.seen.delete(client.seen.values().next().value);
    client.seen.add(key);
    const result = reconstruct(client.job, client.extranonce1, p[2], ntime,
      Number.parseInt(p[4], 16), p[5] === undefined ? null : Number.parseInt(p[5], 16), client.mask);
    const hashValue = BigInt(`0x${result.hash}`);
    const networkTarget = bitsTarget(template.bits);
    if (hashValue > networkTarget && hashValue > difficultyTarget(client.shareDifficulty)) {
      this.reply(client, id, false, [23, 'Low difficulty share', null]); return;
    }
    // Check the tip immediately before submitting a candidate to prevent a
    // template from an obsolete previous block being counted as accepted.
    if (hashValue <= networkTarget) {
      const outcome = await this.rpc.call('submitblock', [result.block]);
      if (outcome !== null) {
        this.reply(client, id, false, [21, `Block rejected: ${outcome}`, null]); return;
      }
      this.log(`BLOCK ACCEPTED: ${result.hash} height=${template.height} address=${client.address}`);
      this.reply(client, id, true);
      await this.refresh().catch((err) => this.log(`Template refresh failed: ${err.message}`));
      return;
    }
    this.reply(client, id, true);
  }
}

function parseOptions(args) {
  const values = {};
  for (let i = 0; i < args.length; i++) {
    if (!args[i].startsWith('--') || !args[i + 1]) throw new Error(`Expected --option value near ${args[i]}`);
    values[args[i].slice(2)] = args[++i];
  }
  const allowed = new Set(['host', 'port', 'rpc-port', 'datadir', 'share-difficulty',
    'poll-seconds', 'allow-low-difficulty']);
  for (const key of Object.keys(values)) if (!allowed.has(key)) throw new Error(`Unknown option --${key}`);
  const options = {
    host: values.host || '127.0.0.1', port: Number(values.port || 3333),
    rpcPort: Number(values['rpc-port'] || 19431),
    dataDir: values.datadir || path.join(process.env.LOCALAPPDATA || process.env.HOME || '.', 'BTCNative2-2016'),
    shareDifficulty: Number(values['share-difficulty'] || 1024),
    pollSeconds: Number(values['poll-seconds'] || 5),
    allowLowDifficulty: values['allow-low-difficulty'] === 'true',
  };
  if (values['allow-low-difficulty'] !== undefined &&
      !['true', 'false'].includes(values['allow-low-difficulty'])) {
    throw new Error('--allow-low-difficulty must be true or false');
  }
  for (const k of ['port', 'rpcPort', 'pollSeconds']) {
    if (!Number.isSafeInteger(options[k]) || options[k] < 1) throw new Error(`${k} must be a positive integer`);
  }
  if (!Number.isFinite(options.shareDifficulty) || options.shareDifficulty < 0.000001 ||
      options.shareDifficulty > 1_000_000_000) throw new Error('share-difficulty must be between 0.000001 and 1000000000');
  if (options.port > 65535 || options.rpcPort > 65535 || options.pollSeconds > 3600) throw new Error('Invalid port/poll interval');
  if (!net.isIP(options.host)) throw new Error('--host must be a numeric local IP');
  return options;
}

async function main() {
  const options = parseOptions(process.argv.slice(2));
  const service = new SoloGateway(options);
  await service.start();
  const shutdown = () => { void service.stop().then(() => process.exit(0)); };
  process.on('SIGINT', shutdown); process.on('SIGTERM', shutdown);
}
if (require.main === module) main().catch((err) => { console.error(err.message); process.exitCode = 1; });
module.exports = {DIFF1, SoloGateway, Rpc, buildJob, reconstruct, bitsTarget, heightScript, merkleBranch, parseOptions};
