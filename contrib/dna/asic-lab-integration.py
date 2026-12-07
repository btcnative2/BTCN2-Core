#!/usr/bin/env python3
# Copyright (c) 2026 BTC Native2 contributors
# Distributed under the MIT software license, see COPYING.
"""Run real RandomX + mutated ASIC work against two disposable local nodes."""
import argparse
import asyncio
import importlib.util
import json
from pathlib import Path
import subprocess
import tempfile

spec = importlib.util.spec_from_file_location('lab', Path(__file__).with_name('btcn2-asic-lab.py'))
lab = importlib.util.module_from_spec(spec)
spec.loader.exec_module(lab)


async def cli_raw(bridge, method, *params):
    command = [bridge.args.cli, '-regtest', '-dnaprivatetestnet=1',
               f'-datadir={bridge.args.datadir}', f'-rpcport={bridge.args.rpc_port}', method, *map(str, params)]
    result = await asyncio.to_thread(subprocess.run, command, capture_output=True, text=True, encoding='utf-8', timeout=330)
    if result.returncode:
        raise RuntimeError(result.stderr)
    return result.stdout.strip()


async def run(args):
    suffix = '.exe' if (Path(args.build) / 'bitcoin-cli.exe').exists() else ''
    daemon_name = 'btcnative2d' if (Path(args.build) / ('btcnative2d' + suffix)).exists() else 'bitcoind'
    daemon = str(Path(args.build) / (daemon_name + suffix))
    cli = str(Path(args.build) / ('bitcoin-cli' + suffix))
    processes = []
    bridges = []
    with tempfile.TemporaryDirectory(prefix='btcn2-asic-regtest-') as temp:
        try:
            guard_data = Path(temp) / 'guards'
            guard_data.mkdir()
            for chain_flags in (['-chain=main', '-dnaprivatetestnet=0'], ['-regtest']):
                rejected_start = await asyncio.to_thread(subprocess.run,
                    [daemon, *chain_flags, '-dnaasiclab=1', f'-datadir={guard_data}'],
                    capture_output=True, text=True, encoding='utf-8', timeout=30)
                assert rejected_start.returncode != 0
                assert '-dnaasiclab=1 requires isolated' in rejected_start.stderr, rejected_start.stderr
            for i, enabled in enumerate((True, False)):
                data = Path(temp) / str(i)
                data.mkdir()
                port = args.rpc_port + i
                flags = ['-regtest', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
                         f'-datadir={data}', f'-rpcport={port}', '-rpcbind=127.0.0.1', '-rpcallowip=127.0.0.1',
                         '-listen=0', '-connect=0', '-dnsseed=0', '-fixedseeds=0', '-landiscovery=0',
                         '-btcn2autobootstrap=0', '-uacomment=ASIC-LAB-REGTEST', '-dnadynamiccapacitycheckpoint=0', '-persistmempool=0']
                if enabled:
                    flags.append('-dnaasiclab=1')
                proc = subprocess.Popen([daemon, *flags], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
                processes.append(proc)
                bridge = lab.AsicLab(argparse.Namespace(cli=cli, datadir=str(data), rpc_port=port,
                    network='regtest', address='raw(51)', password='test', share_difficulty=1))
                bridges.append(bridge)
                for _ in range(100):
                    if proc.poll() is not None:
                        raise RuntimeError(f'Test node {i} exited: {proc.returncode}')
                    try:
                        info = await asyncio.to_thread(bridge.rpc, 'getblockchaininfo')
                        break
                    except (RuntimeError, subprocess.TimeoutExpired):
                        await asyncio.sleep(.2)
                else:
                    raise RuntimeError('Node startup timed out')
                assert info['asic_ticket_lab'] is enabled

            active, legacy = bridges
            await active.validate_startup()
            work = await asyncio.to_thread(active.rpc, 'dnacapacitymine', 'raw(51)', 1000, 1, 0, 'true')
            assert work['status'] == 'work_ready' and work['ticket_version'] == 3, work
            assert work['sha_capacity_per_ticket'] == 1 << 68
            await active.publish(work)
            job = active.job
            cb = bytearray.fromhex(job['coinbase_hex'])
            cb[job['extra_offset']:job['extra_offset'] + 2] = bytes.fromhex('beef')
            header = bytearray(job['header'])
            header[68:72] = (int.from_bytes(header[68:72], 'little') + 2).to_bytes(4, 'little')
            version = int.from_bytes(header[:4], 'little')
            header[:4] = ((version & ~lab.MASK) | lab.MASK).to_bytes(4, 'little')
            header[36:68] = lab.base.merkle_root(cb.hex(), job['branches'])
            for nonce in range(10000000):
                header[76:80] = nonce.to_bytes(4, 'little')
                if int.from_bytes(lab.base.sha256d(header), 'little') <= job['network_target']:
                    break
            else:
                raise RuntimeError('SHA test budget exhausted')
            params = ['simulator', job['id'], 'beef', header[68:72][::-1].hex(), f'{nonce:08x}', f'{lab.MASK:08x}']
            raw = bytearray(job['raw'])
            raw[:80] = header
            raw[job['raw_extra_offset']:job['raw_extra_offset'] + 2] = bytes.fromhex('beef')
            rejected = await asyncio.to_thread(legacy.rpc, 'submitblock', raw.hex())
            assert rejected == 'bad-dna-capacity-ticket', rejected
            assert await active.submit_share(params, lab.MASK)
            info = await asyncio.to_thread(active.rpc, 'getblockchaininfo')
            blockhash = lab.base.sha256d(header)[::-1].hex()
            assert info['blocks'] == 1 and info['bestblockhash'] == blockhash

            # Legacy format still validates, including after switching branches.
            mined = await asyncio.to_thread(legacy.rpc, 'dnacapacitymine', 'raw(51)', 1000, 1000000, 0, 'false')
            assert mined['status'] == 'block_mined', mined
            old_raw = await cli_raw(legacy, 'getblock', mined['blockhash'], 0)
            side_result = await asyncio.to_thread(active.rpc, 'submitblock', old_raw)
            assert side_result in (None, 'inconclusive'), side_result
            await cli_raw(active, 'invalidateblock', blockhash)
            final = await asyncio.to_thread(active.rpc, 'getblockchaininfo')
            assert final['bestblockhash'] == mined['blockhash']
            print(json.dumps({'passed': True, 'format3_block': blockhash,
                              'legacy_rejected_format3': rejected, 'legacy_reorg_tip': mined['blockhash'],
                              'sha_capacity': 1 << 68, 'hardware_tested': False}, indent=2))
        finally:
            for bridge in bridges:
                try:
                    await cli_raw(bridge, 'stop')
                except Exception:
                    pass
            for proc in processes:
                try:
                    proc.wait(timeout=30)
                except subprocess.TimeoutExpired:
                    proc.terminate()
                    proc.wait(timeout=10)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--build', required=True, help='Directory containing freshly built bitcoind and bitcoin-cli')
    parser.add_argument('--rpc-port', type=int, default=30891, help='Two consecutive loopback RPC ports')
    asyncio.run(run(parser.parse_args()))
