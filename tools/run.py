from pathlib import Path
import argparse, json, os, re, shutil, struct, subprocess, time
from engine_log import classify_engine_log, has_passed_self_test
from project_layout import standalone_executable
ROOT=Path(__file__).resolve().parents[1]
def main():
 p=argparse.ArgumentParser(); p.add_argument('--headless',action='store_true'); p.add_argument('--import-assets',action='store_true'); p.add_argument('--page',default='menu'); p.add_argument('--self-test',action='store_true'); p.add_argument('--standalone',action='store_true'); p.add_argument('--actions',default=''); p.add_argument('--frames',type=int,default=0); p.add_argument('--resolution',default='1600x900'); p.add_argument('--screenshot',default=''); p.add_argument('--benchmark-seconds',type=float,default=0); p.add_argument('--export',choices=['debug','release']); p.add_argument('--export-dir',default=''); a=p.parse_args()
 env=os.environ.copy(); env['APPDATA']=str(ROOT/'build/userdata'); env['LOCALAPPDATA']=str(ROOT/'build/localdata'); log=ROOT/'build'/('godot_'+a.page+'.log'); cmd=[str(ROOT/'tools/runtime/Godot.exe'),'--path',str(ROOT/'godot'),'--log-file',str(log)];
 if a.standalone: cmd=[str(standalone_executable(ROOT)),'--log-file',str(log)]
 if a.headless: cmd+=['--headless']
 shot=None; cap=None
 if a.import_assets: cmd+=['--editor','--import']
 else:
  cmd+=['--resolution',a.resolution]
  if a.screenshot:
   shot=(ROOT/'build'/a.screenshot).resolve(); shot.parent.mkdir(parents=True,exist_ok=True); cap=shot.parent/('.capture_'+str(os.getpid())+'_'+str(time.time_ns())+'.png'); cmd+=['--write-movie',str(cap)]; a.frames=a.frames or 120; a.benchmark_seconds=max(a.benchmark_seconds,5.0) if 'fixture:visual-map' in a.actions else 0
  if a.frames and not a.benchmark_seconds: cmd+=['--quit-after',str(a.frames)]
  cmd+=['--','--page',a.page]
  if a.self_test: cmd+=['--self-test']
  for x in a.actions.split(','):
   if x: cmd+=['--action',x]
  if a.benchmark_seconds: cmd+=['--benchmark-seconds',str(a.benchmark_seconds)]
 r=subprocess.run(cmd,cwd=ROOT/'godot',env=env,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace'); print(r.stdout,flush=True)
 if shot and cap:
  frames=sorted(shot.parent.glob(cap.stem+'*.png'))
  source=frames[-1] if frames else (cap if cap.is_file() else None)
  if source is None: raise SystemExit('Screenshot capture failed: no PNG frame emitted')
  shutil.copy2(source,shot)
  for f in frames+[cap,cap.with_suffix('.wav')]:
   try: f.unlink(missing_ok=True)
   except OSError: pass
  raw=shot.read_bytes(); w,h=struct.unpack('>II',raw[16:24]) if raw[:8]==b'\x89PNG\r\n\x1a\n' else (0,0)
  if (w,h)!=(1600,900): raise SystemExit(f'Screenshot validation failed: {w}x{h}')
  print(f'Screenshot validated: {w}x{h}',flush=True)
 c=classify_engine_log(r.stdout); ok=r.returncode==0 and not c['engineErrors'] and (not a.self_test or has_passed_self_test(r.stdout))
 if not ok: raise SystemExit(r.returncode or 1)
 raise SystemExit(r.returncode)
if __name__=='__main__': main()
