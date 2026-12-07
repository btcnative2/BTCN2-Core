"""CPU SHA-256d client for the experimental BTCN2 Stratum bridge. Ctrl+C stops."""
import argparse
import hashlib
import json
import os
import multiprocessing
from pathlib import Path
import queue
import socket
import struct
import threading
import time


def sha256d(data):
    return hashlib.sha256(hashlib.sha256(data).digest()).digest()


def decode_job(params):
    job, prev, cb1, cb2, branch, version, bits, ntime, clean = params
    previous = bytes.fromhex(prev)
    assert len(previous) == 32
    previous = b''.join(previous[i:i+4][::-1] for i in range(0,32,4))
    root = sha256d(bytes.fromhex(cb1 + cb2))
    for sibling in branch:
        root = sha256d(root + bytes.fromhex(sibling))
    compact = int(bits,16)
    exponent, mantissa = compact >> 24, compact & 0x7fffff
    target = mantissa << (8*(exponent-3)) if exponent >= 3 else mantissa >> (8*(3-exponent))
    if compact & 0x800000 or not 0 < target < 2**256:
        raise ValueError('Invalid target')
    header = struct.pack('<I',int(version,16)) + previous + root + struct.pack('<III',int(ntime,16),compact,0)
    assert len(header)==80
    return job, header, target, ntime


def run_client(args, password, worker_index=0):
    worker_name=f'{getattr(args, "user", "laptop01")}-{worker_index}'
    messages=queue.Queue(maxsize=1024)
    with socket.create_connection((args.host,args.port),timeout=15) as sock:
        sock.settimeout(None)
        def send(identifier,method,params):
            sock.sendall((json.dumps({'id':identifier,'method':method,'params':params})+'\n').encode())
        def receive():
            try:
                with sock.makefile('rb') as stream:
                    while True:
                        line=stream.readline(65537)
                        if not line:
                            raise ConnectionError('Bridge disconnected')
                        if len(line)>65536:
                            raise ValueError('Oversized Stratum message')
                        messages.put(json.loads(line),timeout=5)
            except Exception as error:
                try:
                    messages.put(error,timeout=1)
                except queue.Full:
                    pass
        threading.Thread(target=receive,daemon=True).start()
        send(0,'mining.configure',[['btcn2-job-invalidation'],{}])
        send(1,'mining.subscribe',['BTCN2-laptop-regtest-workers'])
        send(2,'mining.authorize',[worker_name,password])
        current=None
        authorized=False
        nonce=worker_index
        attempts=0
        submitted=0
        accepted=0
        request_id=2
        jobs=0
        rejected=0
        stale=0
        invalidated=0
        cancel_notifications=0
        active_seconds=0.0
        pending={}
        latencies=[]
        started=time.monotonic()
        last_report=started
        while time.monotonic()-started<args.seconds:
            try:
                message=messages.get(timeout=.1 if current is None else 0)
            except queue.Empty:
                message=None
            while message is not None:
                if isinstance(message,Exception):
                    raise message
                if message.get('id')==1:
                    if message.get('error') or message['result'][2]!=0:
                        raise RuntimeError('This client requires zero-length extranonce')
                elif message.get('id')==2:
                    if message.get('result') is not True:
                        raise RuntimeError('Authorization failed')
                    authorized=True
                    print(f'Worker {worker_index}: Authorized',flush=True)
                elif message.get('method')=='btcn2.job_invalidated':
                    cancel_notifications+=1
                    if current is not None and message.get('params', [None])[0]==current[0]:
                        current=None
                        invalidated+=1
                        print(f'Worker {worker_index}: old job cancelled; waiting for a new ticket',flush=True)
                elif message.get('method')=='mining.notify':
                    current=decode_job(message['params'])
                    if args.benchmark_bits:
                        job,header,target,ntime=current
                        current=(job,header,min(target,(1 << (256-args.benchmark_bits))-1),ntime)
                    jobs+=1
                    nonce=worker_index
                    print(f'Worker {worker_index}: Job {current[0]}',flush=True)
                elif isinstance(message.get('id'),int) and message['id']>2:
                    accepted+=int(message.get('result') is True)
                    rejected+=int(message.get('result') is not True)
                    error=message.get('error') or []
                    stale+=int(message.get('result') is not True and isinstance(error,list) and bool(error) and error[0]==21)
                    sent=pending.pop(message['id'],None)
                    if sent is not None:
                        latencies.append((time.monotonic()-sent)*1000)
                    print(f'Worker {worker_index}: Submit response: '+json.dumps(message),flush=True)
                try:
                    message=messages.get_nowait()
                except queue.Empty:
                    message=None
            if current is not None and authorized:
                job,header,target,ntime=current
                chunk_started=time.perf_counter()
                for _ in range(1024):
                    if nonce>0xffffffff:
                        current=None
                        break
                    digest=sha256d(header[:76]+struct.pack('<I',nonce))
                    attempts+=1
                    if int.from_bytes(digest,'little')<=target:
                        request_id+=1
                        pending[request_id]=time.monotonic()
                        send(request_id,'mining.submit',[worker_name,job,'',ntime,f'{nonce:08x}'])
                        submitted+=1
                        current=None
                        break
                    nonce+=args.workers
                active_seconds+=time.perf_counter()-chunk_started
            now=time.monotonic()
            if now-last_report>=5:
                print(f'Worker {worker_index}: SHA active={attempts/max(active_seconds,1e-9):.0f} H/s wall={attempts/(now-started):.0f} H/s jobs={jobs} submitted={submitted} accepted={accepted} rejected={rejected}',flush=True)
                last_report=now
        report={'worker_index':worker_index,'nonce_start':worker_index,'nonce_stride':args.workers,'seconds':time.monotonic()-started,'active_seconds':active_seconds,
                'sha_attempts':attempts,'active_sha_hps':attempts/max(active_seconds,1e-9),
                'wall_sha_hps':attempts/max(time.monotonic()-started,1e-9),
                'stale':stale,'invalidated_jobs':invalidated,'cancel_notifications':cancel_notifications,'jobs':jobs,'submitted':submitted,'accepted':accepted,'rejected':rejected,
                'pending':len(pending),'mean_response_ms':sum(latencies)/len(latencies) if latencies else None,
                'benchmark_bits':args.benchmark_bits,'target_scope':'client-side filter only; chain consensus unchanged'}
        print(f'Worker {worker_index}: Done: attempts={attempts} submitted={submitted} accepted={accepted}',flush=True)
        return report


def worker_entry(args, password, index, results):
    try:
        results.put((index, run_client(args,password,index)))
    except Exception as error:
        results.put((index, {'error':str(error)}))


def send_report(args, password, report):
    # Use a separate authenticated connection after all mining workers finish.
    with socket.create_connection((args.host,args.port),timeout=15) as sock:
        sock.settimeout(15)
        with sock.makefile('rb') as stream:
            for identifier, method, params in [(2,'mining.authorize',[getattr(args,'user','laptop-benchmark'),password]),
                                              (1000000000,'benchmark.report',[report])]:
                sock.sendall((json.dumps({'id':identifier,'method':method,'params':params})+'\n').encode())
                while True:
                    line=stream.readline(65537)
                    if not line or len(line)>65536:
                        raise ConnectionError('Invalid or closed report connection')
                    response=json.loads(line)
                    if response.get('id')==identifier:
                        error=response.get('error') or []
                        if identifier==1000000000 and isinstance(error,list) and len(error)>1 and error[1]=='unsupported method':
                            print('Host telemetry unsupported; benchmark-result.json is saved locally',flush=True)
                            return False
                        if response.get('result') is not True:
                            raise RuntimeError('Host rejected authorization or benchmark report')
                        break
    print('Host report saved: True',flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--host',required=True)
    parser.add_argument('--user',default='laptop01',help='Solo login: YOUR_BTCN2_ADDRESS.worker')
    parser.add_argument('--port',type=int,default=3333)
    parser.add_argument('--seconds',type=int,default=120)
    parser.add_argument('--workers',type=int,default=1,help='Parallel SHA processes; disjoint nonce partitions')
    parser.add_argument('--benchmark-bits',type=int,default=0,
                        help='Additional client-side target: require this many leading zero bits')
    args=parser.parse_args()
    if not 0 <= args.benchmark_bits <= 64 or args.seconds <= 0 or not 1 <= args.workers <= 64:
        parser.error('benchmark-bits must be 0..64, seconds positive, workers 1..64')
    password=os.environ.get('BTCN2_STRATUM_PASSWORD')
    if not password:
        parser.error('Set BTCN2_STRATUM_PASSWORD first')
    started=time.monotonic()
    if args.workers==1:
        reports=[run_client(args,password)]
    else:
        context=multiprocessing.get_context('spawn')
        results=context.Queue()
        processes=[]
        reports_by_index={}
        try:
            for index in range(args.workers):
                process=context.Process(target=worker_entry,args=(args,password,index,results))
                process.start()
                processes.append(process)
            deadline=started+args.seconds+45
            while len(reports_by_index)<args.workers:
                try:
                    index,result=results.get(timeout=.2)
                except queue.Empty:
                    if time.monotonic()>deadline or any(p.exitcode not in (None,0) for p in processes):
                        raise RuntimeError('SHA worker failed or timed out')
                    continue
                if 'error' in result:
                    raise RuntimeError(f'Worker {index}: {result["error"]}')
                reports_by_index[index]=result
            reports=[reports_by_index[i] for i in range(args.workers)]
        finally:
            for process in processes:
                process.join(timeout=1)
                if process.is_alive():
                    process.terminate()
                    process.join(timeout=5)
            results.close()
            results.join_thread()
    report=aggregate_reports(reports,time.monotonic()-started,args.benchmark_bits)
    Path(__file__).with_name('benchmark-result.json').write_text(json.dumps(report,indent=2),encoding='utf-8')
    print(json.dumps(report),flush=True)
    send_report(args,password,report)


def aggregate_reports(reports, seconds, benchmark_bits):
    # Summed active rates estimate simultaneous SHA capacity; wall rate includes all idle/startup time.
    attempts=sum(r['sha_attempts'] for r in reports)
    latencies=[(r['mean_response_ms'],r['accepted']+r['rejected']) for r in reports if r['mean_response_ms'] is not None]
    responses=sum(n for _,n in latencies)
    return {'workers':len(reports),'seconds':seconds,'sha_attempts':attempts,
            'active_seconds':sum(r['active_seconds'] for r in reports),
            'active_sha_hps':sum(r['active_sha_hps'] for r in reports),
            'active_rate_scope':'sum of per-worker active rates; workers need not be active simultaneously',
            'wall_sha_hps':attempts/max(seconds,1e-9),
            **{key:sum(r[key] for r in reports) for key in ('jobs','submitted','accepted','rejected','pending','stale','invalidated_jobs','cancel_notifications')},
            'mean_response_ms':sum(value*n for value,n in latencies)/responses if responses else None,
            'benchmark_bits':benchmark_bits,'target_scope':'client-side filter only; chain consensus unchanged',
            'worker_reports':reports}


if __name__=='__main__':
    try:
        main()
    except KeyboardInterrupt:
        print('Stopped')
    except Exception as error:
        raise SystemExit(str(error))
