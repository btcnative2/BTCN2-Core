'use strict';
// Runs only on disposable, locally peered Native2 nodes; never touches a user's datadir.
const test = require('node:test');
const assert = require('node:assert/strict');
const crypto = require('node:crypto');
const fs = require('node:fs');
const net = require('node:net');
const os = require('node:os');
const path = require('node:path');
const {spawn} = require('node:child_process');
const {Rpc, SoloGateway, bitsTarget, reconstruct} = require('./stratum-solo');

const DEFAULT_EXE = path.resolve(__dirname,
  '../../../../BTC-Native2-2016-Windows-x64/BTC-Native2-2016-Windows-x64/btcnative2d.exe');
const NODE_EXE = process.env.N2_BITCOIND || DEFAULT_EXE;
const ADDRESS = 'btn21qzq38jq92etn8vyys8r0vpj37720j2jnnchwt2l';
const sha256d = (input) => {
  const first = crypto.createHash('sha256').update(input).digest();
  return crypto.createHash('sha256').update(first).digest();
};
const sleep = (ms) => new Promise((resolve) => setTimeout(resolve, ms));
async function port() {
  const server = net.createServer();
  await new Promise((resolve, reject) => server.once('error', reject).listen(0, '127.0.0.1', resolve));
  const num = server.address().port;
  await new Promise((resolve) => server.close(resolve));
  return num;
}
async function isolatedPorts(count) {
  const ports = [];
  while (ports.length < count) {
    const candidate = await port();
    // Modern Bitcoin Core also listens on P2P port + 1 for v2 transport.
    if (ports.every((existing) => Math.abs(existing - candidate) > 2)) ports.push(candidate);
  }
  return ports;
}
async function until(fn, label, ms = 20000) {
  const deadline = Date.now() + ms;
  let last;
  while (Date.now() < deadline) {
    try { const result = await fn(); if (result) return result; }
    catch (e) { last = e; }
    await sleep(150);
  }
  throw new Error(`Timeout waiting for ${label}: ${last?.message || 'no result'}`);
}
function startNode(dir, rpcPort, p2pPort, peerPort, logs) {
  const args = ['-chain=main', `-datadir=${dir}`, `-rpcport=${rpcPort}`, `-port=${p2pPort}`,
    '-server=1', '-listen=1', '-dnsseed=0', '-discover=0', '-listenonion=0',
    '-natpmp=0', '-onlynet=ipv4', `-connect=127.0.0.1:${peerPort}`, '-printtoconsole=1'];
  const proc = spawn(NODE_EXE, args, {windowsHide: true, stdio: ['ignore', 'pipe', 'pipe']});
  for (const stream of [proc.stdout, proc.stderr]) stream.on('data', (data) => {
    logs.push(String(data)); if (logs.length > 100) logs.shift();
  });
  return proc;
}
async function connectStratum(host, tcpPort) {
  const socket = net.createConnection({host, port: tcpPort});
  await new Promise((resolve, reject) => { socket.once('connect', resolve); socket.once('error', reject); });
  const messages = []; let wait;
  let buf = '';
  socket.on('data', (chunk) => {
    buf += chunk.toString('utf8');
    let pos;
    while ((pos = buf.indexOf('\n')) >= 0) {
      messages.push(JSON.parse(buf.slice(0, pos)));
      buf = buf.slice(pos + 1);
      if (wait) { wait(); wait = null; }
    }
  });
  return {
    socket,
    send(id, method, params) { socket.write(JSON.stringify({id, method, params}) + '\n'); },
    async receive(predicate) {
      return until(async () => {
        const idx = messages.findIndex(predicate);
        if (idx !== -1) return messages.splice(idx, 1)[0];
        await Promise.race([new Promise((r) => { wait = r; }), sleep(100)]);
        return null;
      }, 'Stratum message');
    },
  };
}

test('real Native2 main-chain GBT -> Stratum -> accepted block -> P2P relay -> coinbase payout',
  {skip: !fs.existsSync(NODE_EXE) ? `Native2 bitcoind missing: ${NODE_EXE}` : false, timeout: 90000},
  async (t) => {
    const root = fs.mkdtempSync(path.join(os.tmpdir(), 'native2-bitaxe-integration-'));
    const a = path.join(root, 'A'); const b = path.join(root, 'B');
    fs.mkdirSync(a); fs.mkdirSync(b);
    const [rpcA, rpcB, p2pA, p2pB, stratumPort] = await isolatedPorts(5);
    const logs = [];
    const procs = [startNode(a, rpcA, p2pA, p2pB, logs),
      startNode(b, rpcB, p2pB, p2pA, logs)];
    const rpc = new Rpc({dataDir: a, rpcPort: rpcA});
    const peerRpc = new Rpc({dataDir: b, rpcPort: rpcB});
    let gateway; let client;
    try {
      await until(() => rpc.call('getblockchaininfo'), 'node A RPC');
      await until(() => peerRpc.call('getblockchaininfo'), 'node B RPC');
      await until(async () => (await rpc.call('getconnectioncount')) > 0, 'P2P handshake');
      const addressInfo = await rpc.call('validateaddress', [ADDRESS]);
      assert.equal(addressInfo.isvalid, true, 'Payout address is Native2-valid');

      // Mine a recent block so that both peers exit Initial Block Download.
      const bootstrap = await rpc.call('generatetoaddress', [1, ADDRESS]);
      assert.equal(bootstrap.length, 1);
      await until(async () => (await peerRpc.call('getblockcount')) >= 1, 'first block P2P relay');

      const initial = await rpc.call('getblocktemplate', [{rules: ['segwit']}]);
      assert.equal(initial.height, 2);
      gateway = new SoloGateway({host: '127.0.0.1', port: stratumPort,
        dataDir: a, rpcPort: rpcA, pollSeconds: 1, shareDifficulty: 1024,
        allowLowDifficulty: true}, rpc, () => {});
      await gateway.start();
      client = await connectStratum('127.0.0.1', stratumPort);
      client.send(1, 'mining.configure', [['version-rolling'], {'version-rolling.mask': '1fffe000'}]);
      assert.equal((await client.receive((m) => m.id === 1)).result['version-rolling'], true);
      client.send(2, 'mining.subscribe', ['N2-integration']);
      const sub = await client.receive((m) => m.id === 2);
      client.send(3, 'mining.authorize', [ADDRESS + '.test', 'x']);
      assert.equal((await client.receive((m) => m.id === 3)).result, true);
      const difficulty = (await client.receive((m) => m.method === 'mining.set_difficulty')).params[0];
      assert.ok(difficulty < 1, 'Automatically reduce share difficulty for easy network');
      const notice = await client.receive((m) => m.method === 'mining.notify');
      const work = [...gateway.clients][0].job;
      assert.equal(notice.params[0], work.id);

      const extra1 = Buffer.from(sub.result[1], 'hex');
      const ntime = Number.parseInt(notice.params[7], 16);
      const header = reconstruct(work, extra1, '00000000', ntime, 0, null, 0).header;
      const target = bitsTarget(notice.params[6]);
      let found = false; let nonce;
      for (nonce = 0; nonce < 8_000_000; nonce++) {
        header.writeUInt32LE(nonce, 76);
        if (BigInt('0x' + Buffer.from(sha256d(header)).reverse().toString('hex')) <= target) {
          found = true; break;
        }
      }
      assert.equal(found, true, 'Find SHA256d nonce satisfying real consensus target');
      client.send(4, 'mining.submit', [ADDRESS + '.test', work.id, '00000000',
        ntime.toString(16).padStart(8, '0'), nonce.toString(16).padStart(8, '0')]);
      const reply = await client.receive((m) => m.id === 4);
      assert.equal(reply.result, true, JSON.stringify(reply.error));
      const hash = await rpc.call('getblockhash', [2]);
      const block = await rpc.call('getblock', [hash, 2]);
      assert.equal(block.tx[0].vout[0].scriptPubKey.hex, addressInfo.scriptPubKey);
      await until(async () => (await peerRpc.call('getblockhash', [2])) === hash, 'new block P2P relay');
      t.diagnostic(`Accepted height=2 hash=${hash}; second node synchronized; coinbase pays ${ADDRESS}`);
    } catch (err) {
      t.diagnostic(`Native2 node output (last messages): ${logs.join('').slice(-4000)}`);
      throw err;
    } finally {
      if (client) client.socket.destroy();
      if (gateway) await gateway.stop();
      await Promise.allSettled([rpc, peerRpc].map((r) => r.call('stop')));
      await Promise.all(procs.map(async (proc) => {
        if (proc.exitCode === null) {
          await Promise.race([new Promise((resolve) => proc.once('exit', resolve)), sleep(3000)]);
          if (proc.exitCode === null) proc.kill();
        }
      }));
      fs.rmSync(root, {recursive: true, force: true, maxRetries: 5, retryDelay: 200});
    }
  });
