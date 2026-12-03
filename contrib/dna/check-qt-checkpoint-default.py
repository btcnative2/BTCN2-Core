"""Isolated Qt default/checkpoint and explicit opt-out regression test."""
import argparse, json, pathlib, subprocess, tempfile, time

p = argparse.ArgumentParser()
p.add_argument('--qt', type=pathlib.Path, required=True)
p.add_argument('--bin', type=pathlib.Path, required=True)
opts = p.parse_args()
root = pathlib.Path(tempfile.mkdtemp(prefix='btcn2-qt-default-'))
source, target = root/'source', root/'target'
source.mkdir(); target.mkdir()
flags = ['-regtest=1', '-dnaprivatetestnet=1', '-dnarequirecapacityticket=1',
         '-server=1', '-dnsseed=0', '-fixedseeds=0', '-discover=0', '-natpmp=0',
         '-listenonion=0', '-landiscovery=0', '-btcn2autobootstrap=0']
processes = []

def rpc(data, port, method, *args):
    result = subprocess.run([str(opts.bin/'bitcoin-cli.exe'), '-regtest', '-dnaprivatetestnet=1',
                             f'-datadir={data}', f'-rpcport={port}', method, *map(str,args)],
                            capture_output=True, text=True, timeout=120)
    if result.returncode: raise RuntimeError(result.stderr)
    try: return json.loads(result.stdout)
    except json.JSONDecodeError: return result.stdout.strip()

def wait(test, seconds=100):
    deadline = time.monotonic()+seconds
    while time.monotonic()<deadline:
        try:
            value=test()
            if value: return value
        except RuntimeError: pass
        time.sleep(.25)
    raise RuntimeError('Condition timed out')

def start_qt(*extra):
    before=(target/'dna-private-testnet/debug.log').stat().st_size if (target/'dna-private-testnet/debug.log').exists() else 0
    process=subprocess.Popen([str(opts.qt),*flags,f'-datadir={target}','-rpcport=39785',
                              '-port=39784','-autotor=0','-listen=0','-min','-splash=0','-debug=qt',
                              '-addnode=127.0.0.1:39783',*extra],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    processes.append((process,target,39785))
    wait(lambda: rpc(target,39785,'getblockchaininfo'))
    return process,before

def policy_log(offset, expected):
    path=target/'dna-private-testnet/debug.log'
    def matches():
        with path.open('rb') as f: f.seek(offset); text=f.read().decode(errors='replace')
        return 'Qt dynamic RandomX checkpoint: '+expected in text
    wait(matches)

def stop(process,data,port):
    rpc(data,port,'stop'); process.wait(timeout=45)

results={}
try:
    sp=subprocess.Popen([str(opts.bin/'btcnative2d.exe'),*flags,f'-datadir={source}',
                         '-rpcport=39782','-port=39783','-bind=127.0.0.1:39783','-connect=0'],
                        stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL,
                        creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    processes.append((sp,source,39782))
    wait(lambda: rpc(source,39782,'getblockchaininfo'))
    mined=rpc(source,39782,'dnacapacitymine','raw(51)',300,100,0)
    assert mined['height']==1
    qp,offset=start_qt()
    policy_log(offset,'true')
    info=wait(lambda: (i if i['blocks']==i['randomx_header_checkpoint_height']==1 else None)
              if (i:=rpc(target,39785,'getblockchaininfo')) else None)
    assert info['bestblockhash']==mined['blockhash']
    results['qt_default_checkpoint_and_sync']='PASS'
    stop(qp,target,39785)
    qp,offset=start_qt('-dnadynamiccapacitycheckpoint=0')
    policy_log(offset,'false')
    assert rpc(target,39785,'getblockchaininfo')['randomx_header_checkpoint_height']==-1
    results['explicit_cli_opt_out']='PASS'
    stop(qp,target,39785)
    (target/'bitcoin.conf').write_text('dnadynamiccapacitycheckpoint=0\n')
    qp,offset=start_qt()
    policy_log(offset,'false')
    results['config_opt_out']='PASS'
    stop(qp,target,39785)
    qp,offset=start_qt('-dnadynamiccapacitycheckpoint=1')
    policy_log(offset,'true')
    results['cli_overrides_config']='PASS'
    (root/'RESULTS.json').write_text(json.dumps(results,indent=2))
    print(json.dumps({'tests':results,'data':str(root)}),flush=True)
finally:
    for process,data,port in reversed(processes):
        if process.poll() is None:
            stop(process,data,port)
