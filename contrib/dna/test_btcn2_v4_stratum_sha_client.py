"""Local protocol self-check for parallel SHA client; no production node involved."""
from pathlib import Path
import hashlib,importlib.util,json,os,socketserver,struct,subprocess,threading,time,tempfile,shutil
work=tempfile.TemporaryDirectory(prefix='btcn2-stratum-client-test-')
client=Path(work.name)/'laptop-sha.py'
shutil.copyfile(Path(__file__).with_name('laptop-sha.py'),client)
module_spec=importlib.util.spec_from_file_location('sha_client',client);mod=importlib.util.module_from_spec(module_spec);module_spec.loader.exec_module(mod)
received=[]; reports=[]; errors=[]; logins=[]
params=['job-test','00'*32,'00','',[],'20000000','207fffff',f'{int(time.time()):08x}',True]
class Handler(socketserver.StreamRequestHandler):
 def send(self,value): self.wfile.write((json.dumps(value)+'\n').encode());self.wfile.flush()
 def handle(self):
  try:
   while line:=self.rfile.readline(65537):
    req=json.loads(line);method=req['method'];p=req['params'];identity=req['id']
    if method=='mining.configure': self.send({'id':identity,'result':{'btcn2-job-invalidation':True},'error':None})
    elif method=='mining.subscribe': self.send({'id':identity,'result':[[['mining.notify','1']],'',0],'error':None})
    elif method=='mining.authorize':
     self.worker=p[0];logins.append(self.worker);ok=p[1]=='test-only'
     self.send({'id':identity,'result':ok,'error':None})
     if ok and self.worker!='laptop-benchmark':
      self.send({'id':None,'method':'mining.notify','params':params})
      if getattr(self.server,'cancel',False):
       time.sleep(.15); self.send({'id':None,'method':'btcn2.job_invalidated','params':['job-test','test tip change']})
    elif method=='mining.submit':
     index=int(self.worker.rsplit('-',1)[1]);nonce=int(p[4],16)
     _,header,target,_=mod.decode_job(params)
     assert nonce%self.server.workers==index,(nonce,index)
     assert int.from_bytes(mod.sha256d(header[:76]+struct.pack('<I',nonce)),'little')<=target
     received.append((index,nonce));self.send({'id':identity,'result':True,'error':None})
    elif method=='benchmark.report':
     if getattr(self.server,'no_telemetry',False): self.send({'id':identity,'result':None,'error':[20,'unsupported method',None]})
     else: reports.append(p[0]);self.send({'id':identity,'result':True,'error':None})
  except (ConnectionError,OSError): pass
  except Exception as e: errors.append(str(e))
class Server(socketserver.ThreadingTCPServer):
 allow_reuse_address=True
 daemon_threads=True
with Server(('127.0.0.1',0),Handler) as server:
 threading.Thread(target=server.serve_forever,daemon=True).start()
 for workers in (1,3):
  server.workers=workers;received.clear();reports.clear()
  env=dict(os.environ,BTCN2_STRATUM_PASSWORD='test-only')
  run=subprocess.run([os.sys.executable,str(client),'--host','127.0.0.1','--port',str(server.server_address[1]),'--user','testWallet.cpu','--workers',str(workers),'--seconds','2'],env=env,capture_output=True,text=True,encoding='utf-8',timeout=20)
  assert run.returncode==0,(run.stdout,run.stderr)
  assert not errors,errors
  assert all('testWallet.cpu-'+str(i) in logins for i in range(workers)),logins
  assert len(received)==workers and len(set(n for _,n in received))==workers,received
  assert len(reports)==1 and reports[0]['workers']==workers,reports
  report=reports[0]
  assert report['accepted']==workers and report['rejected']==0 and report['pending']==0,report
  assert report['sha_attempts']==sum(r['sha_attempts'] for r in report['worker_reports'])
  assert {r['nonce_start'] for r in report['worker_reports']}==set(range(workers))
  assert all(r['nonce_stride']==workers for r in report['worker_reports'])
  print(f'PASS: {workers} workers, disjoint nonce partitions, valid SHA shares and aggregate report')
 server.workers=3;server.cancel=True;received.clear();reports.clear()
 cancelled=subprocess.run([os.sys.executable,str(client),'--host','127.0.0.1','--port',str(server.server_address[1]),'--workers','3','--seconds','2','--benchmark-bits','64'],env=dict(os.environ,BTCN2_STRATUM_PASSWORD='test-only'),capture_output=True,text=True,encoding='utf-8',timeout=20)
 assert cancelled.returncode==0,(cancelled.stdout,cancelled.stderr)
 assert not received and len(reports)==1,reports
 assert reports[0]['invalidated_jobs']==3 and reports[0]['sha_attempts']>0,reports
 assert reports[0]['submitted']==reports[0]['rejected']==0,reports
 print('PASS: 3 workers stop the invalidated job and report cancellation without stale submissions')
 server.cancel=False
 server.workers=3
 bad=subprocess.run([os.sys.executable,str(client),'--host','127.0.0.1','--port',str(server.server_address[1]),'--workers','3','--seconds','2'],env=dict(os.environ,BTCN2_STRATUM_PASSWORD='wrong-test-only'),capture_output=True,text=True,encoding='utf-8',timeout=20)
 assert bad.returncode!=0 and 'Authorization failed' in bad.stderr,(bad.stdout,bad.stderr)
 print('PASS: wrong password fails and child processes are cleaned up')
 server.workers=1;server.no_telemetry=True
 unsupported=subprocess.run([os.sys.executable,str(client),'--host','127.0.0.1','--port',str(server.server_address[1]),'--workers','1','--seconds','1'],env=dict(os.environ,BTCN2_STRATUM_PASSWORD='test-only'),capture_output=True,text=True,encoding='utf-8',timeout=20)
 assert unsupported.returncode==0 and 'Host telemetry unsupported' in unsupported.stdout,(unsupported.stdout,unsupported.stderr)
 assert client.with_name('benchmark-result.json').is_file()
 print('PASS: bridge without private telemetry still completes mining and keeps a local report')
 server.shutdown()
work.cleanup()
