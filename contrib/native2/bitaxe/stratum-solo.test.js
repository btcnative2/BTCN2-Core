'use strict';
const test = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const net = require('node:net');
const {SoloGateway, buildJob, reconstruct, bitsTarget, heightScript, parseOptions} = require('./stratum-solo');

const hash = (data) => crypto.createHash('sha256').update(data).digest();
const sha256d = (data) => hash(hash(data));
const displayedHash = (data) => Buffer.from(data).reverse().toString('hex');
const now = Math.floor(Date.now() / 1000);
const template = {
  height: 1, previousblockhash: '0000004cba78c3e592e47b5d9b2dc974f39e943f9ff1896cd962271c2593effb',
  bits: '1f00ffff', version: 0x20000000, curtime: now, mintime: now - 1, // Fast unit-test target.
  coinbasevalue: 5000000000, transactions: [],
  default_witness_commitment: '6a24aa21a9ed' + sha256d(Buffer.alloc(64)).toString('hex'),
};
const script = '0014' + 'ab'.repeat(20);

test('BIP34 height script and complete SegWit coinbase are serialized correctly', () => {
  assert.equal(heightScript(1).toString('hex'), '51');
  assert.equal(heightScript(16).toString('hex'), '60');
  assert.equal(heightScript(17).toString('hex'), '0111');
  assert.equal(heightScript(128).toString('hex'), '028000');
  const job = buildJob(template, script, Buffer.from('01020304', 'hex'), '7');
  assert.equal(job.notify[1], Buffer.from(template.previousblockhash, 'hex').swap32().toString('hex'));
  assert.equal(job.notify[4].length, 0);
  const block = Buffer.from(reconstruct(job, Buffer.from('01020304', 'hex'),
    '00000000', now, 0, null, 0).block, 'hex');
  assert.equal(block.subarray(0, 4).readUInt32LE(), 0x20000000);
  assert.equal(block.subarray(80, 87).toString('hex'), '01020000000001');
  assert.ok(block.includes(Buffer.from(template.default_witness_commitment, 'hex')));
  assert.ok(block.includes(Buffer.from('0120' + '00'.repeat(32), 'hex')));
  assert.equal(block.subarray(-4).toString('hex'), '00000000');
});

test('difficulty bits and configuration validation', () => {
  assert.equal(bitsTarget('1f00ffff'), (0xffffn << 224n));
  assert.equal(bitsTarget('1d00ffff'), (0xffffn << 208n));
  assert.equal(parseOptions(['--host', '127.0.0.1', '--share-difficulty', '0.00001']).shareDifficulty, 0.00001);
  assert.throws(() => parseOptions(['--share-difficulty', '0']), /share-difficulty/);
  assert.throws(() => parseOptions(['--host', 'pool.example.com']), /numeric local IP/);
  assert.equal(parseOptions(['--allow-low-difficulty', 'true']).allowLowDifficulty, true);
  assert.throws(() => parseOptions(['--allow-low-difficulty', '1']), /must be true or false/);
});

test('merkle branch uses real transaction IDs, not witness hashes', () => {
  for (const count of [1, 2, 3, 4, 5]) {
    const transactions = Array.from({length: count}, (_, i) => ({
      txid: displayedHash(sha256d(Buffer.from('txid:' + i))), data: '00',
    }));
    const localTemplate = {...template, transactions};
    const en1 = Buffer.from('01020304', 'hex');
    const job = buildJob(localTemplate, script, en1, 'abc');
    const actual = reconstruct(job, en1, '00000000', now, 0, null, 0).header.subarray(36, 68);
    const coinbase = Buffer.concat([job.coinb1, en1, Buffer.alloc(4), job.coinb2]);
    let layer = [sha256d(coinbase), ...transactions.map((tx) => Buffer.from(tx.txid, 'hex').reverse())];
    while (layer.length > 1) {
      if (layer.length % 2) layer.push(layer[layer.length - 1]);
      const next = [];
      for (let i = 0; i < layer.length; i += 2) next.push(sha256d(Buffer.concat([layer[i], layer[i + 1]])));
      layer = next;
    }
    assert.deepEqual(actual, layer[0], `Correct merkle root with ${count} transactions`);
  }
});

test('Bitaxe safety guard rejects impractically easy public-chain settings', async () => {
  const rpc = {call: async () => template};
  const gateway = new SoloGateway({host: '127.0.0.1', port: 0, pollSeconds: 5,
    shareDifficulty: 1024}, rpc, () => {});
  await assert.rejects(gateway.start(), /Unsafe Bitaxe mining/);
  assert.equal(gateway.server.listening, false);
});

test('Stratum subscribe, authorize, submit real SHA256d block, reject duplicate and wrong worker', async () => {
  const submitted = [];
  const rpc = {call: async (method, params) => {
    if (method === 'getblocktemplate') return template;
    if (method === 'validateaddress') return {isvalid: params[0] === 'btn21qtestaddress0000', scriptPubKey: script};
    if (method === 'submitblock') { submitted.push(params[0]); return null; }
    throw Error(`Unexpected RPC ${method}`);
  }};
  const logs = [];
  const gateway = new SoloGateway({host: '127.0.0.1', port: 0, pollSeconds: 100,
    shareDifficulty: 0.00001, allowLowDifficulty: true}, rpc, (s) => logs.push(s));
  await gateway.start();
  const client = net.createConnection({port: gateway.server.address().port, host: '127.0.0.1'});
  const lines = []; let wake;
  client.setEncoding('utf8'); let buffer = '';
  client.on('data', (part) => {
    buffer += part;
    let end;
    while ((end = buffer.indexOf('\n')) >= 0) {
      lines.push(JSON.parse(buffer.slice(0, end)));
      buffer = buffer.slice(end + 1);
      if (wake) { wake(); wake = null; }
    }
  });
  async function receive(predicate) {
    for (let i = 0; i < 50; i++) {
      const idx = lines.findIndex(predicate);
      if (idx >= 0) return lines.splice(idx, 1)[0];
      await Promise.race([new Promise((r) => { wake = r; }), new Promise((r) => setTimeout(r, 100))]);
    }
    throw Error('Timed out waiting for Stratum response');
  }
  const send = (id, method, params) => client.write(JSON.stringify({id, method, params}) + '\n');
  try {
    send(1, 'mining.configure', [['version-rolling'], {}]);
    assert.equal((await receive((m) => m.id === 1)).result['version-rolling'], true);
    send(2, 'mining.subscribe', []);
    const subscription = await receive((m) => m.id === 2);
    assert.equal(subscription.result[2], 4);
    send(3, 'mining.authorize', ['btn21qtestaddress0000.worker1', 'x']);
    assert.equal((await receive((m) => m.id === 3)).result, true);
    assert.equal((await receive((m) => m.method === 'mining.set_difficulty')).params[0], 0.00001);
    const notify = await receive((m) => m.method === 'mining.notify');
    const work = [...gateway.clients][0].job;
    assert.equal(notify.params[0], work.id);
    const en1 = Buffer.from(subscription.result[1], 'hex');
    const header = reconstruct(work, en1, '00000000', now, 0, null, 0).header;
    const target = bitsTarget(template.bits);
    let solved = false; let nonce = 0;
    for (; nonce < 1_000_000; nonce++) {
      header.writeUInt32LE(nonce, 76);
      if (BigInt('0x' + displayedHash(sha256d(header))) <= target) { solved = true; break; }
    }
    assert.equal(solved, true, 'Find a genuine low-difficulty block header');
    const candidate = reconstruct(work, en1, '00000000', now, nonce, null, 0);
    assert.equal(candidate.header.toString('hex'), header.toString('hex'), 'Reconstructed header bytes must match');
    assert.equal(candidate.hash, displayedHash(sha256d(header)), 'Submitted header matches solved header');
    assert.ok(BigInt(`0x${candidate.hash}`) <= target, 'Candidate meets the network target');
    const params = ['btn21qtestaddress0000.worker1', work.id, '00000000',
      now.toString(16).padStart(8, '0'), nonce.toString(16).padStart(8, '0')];
    send(4, 'mining.submit', params);
    const shareReply = await receive((m) => m.id === 4);
    assert.equal(shareReply.result, true, JSON.stringify(shareReply.error));
    assert.equal(submitted.length, 1);
    assert.ok(logs.some((line) => line.startsWith('BLOCK ACCEPTED')));
    send(5, 'mining.submit', params);
    assert.equal((await receive((m) => m.id === 5)).result, false);
    send(6, 'mining.submit', ['btn21qtestaddress0000.attacker', ...params.slice(1)]);
    assert.equal((await receive((m) => m.id === 6)).result, false);
    send(7, 'mining.submit', [...params, 'ffffffff']);
    assert.equal((await receive((m) => m.id === 7)).error[1], 'Version bits exceed negotiated mask');
    let wrongNonce = 0;
    while (true) {
      const share = reconstruct(work, en1, '00000000', now, wrongNonce, null, 0);
      if (BigInt(`0x${share.hash}`) > target * 2n) break;
      wrongNonce++;
    }
    send(8, 'mining.submit', [...params.slice(0, 4), wrongNonce.toString(16).padStart(8, '0')]);
    assert.equal((await receive((m) => m.id === 8)).error[1], 'Low difficulty share');
  } finally { client.destroy(); await gateway.stop(); }
});
