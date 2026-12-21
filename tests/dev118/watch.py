from pathlib import Path
import subprocess,json,sys,os,shutil,statistics as st,hashlib
root=Path.cwd()
w=root/"build/truss_dev118"
label=sys.argv[1]
out=w/("watch_"+label)
release=label.startswith("rel")
exe=root/"dist/windows-truss-dev118/零和轨道.exe" if release else root/"tools/runtime/Godot.exe"
binary=exe.parent/"moonflight.windows.template_release.x86_64.dll" if release else root/"godot/bin/moonflight.windows.template_debug.x86_64.dll"
def sha(p):
 with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
out.mkdir(exist_ok=True)
results={'sha256':sha(binary),'release':release,'views':{}}
for view in sys.argv[2:] or ['enemy-paused','player-paused','enemy-live','player-live']:
 d=out/view;profile=d/'appdata/MoonFlightCPP'
 profile.mkdir(parents=True,exist_ok=True)
 (d/'localdata').mkdir(exist_ok=True)
 seed=root/'build/ui_restore2/native_profiles/20261216T165130299654Z/assembly_1920x1057/appdata/MoonFlightCPP/shader_cache'
 if seed.exists():shutil.copytree(seed,profile/'shader_cache',dirs_exist_ok=True)
 (profile/'settings.json').write_text(json.dumps(dict(language='zh-CN',uiStyle='second_sun',maxFPS=240,showEffects=True,showParticles=True,showShadows=True,materialDetail='ultra',renderScale=1.)))
 args=[str(exe)]+([] if release else ['--path',str(root/'godot')])+['--resolution','1920x1057','--position','0,0','--disable-vsync','--log-file',str(d/'engine.log'),'--','--benchmark-seconds','4','--page','flight','--frame-limit','240','--action','fixture:combat-preset-fleet-10km','--benchmark-ships-per-side','10' if 'fleet20' in label else '3','--benchmark-view',view,'--profile-combat']
 if 'f3' in label:args+=['--action','debug_overlay:on']
 with (d/'stdout.log').open('wb') as f:
  r=subprocess.run(args,cwd=exe.parent if release else root/'godot',env=dict(os.environ,APPDATA=str(d/'appdata'),LOCALAPPDATA=str(d/'localdata')),stdout=f,stderr=subprocess.STDOUT,timeout=70,creationflags=subprocess.CREATE_NO_WINDOW)
 if r.returncode or not (profile/'combat_frame_trace.json').exists():
  print((d/'stdout.log').read_text(encoding='utf8',errors='replace')[:520]);raise RuntimeError(view)
 data=json.loads((profile/'diagnostics.json').read_text(encoding='utf8'))
 trace=json.loads((profile/'combat_frame_trace.json').read_text(encoding='utf8'))
 assert trace and all(t['paused']==view.endswith('paused') and abs(t['pixelsPerM']-2.108)<.001 for t in trace),trace[0]
 assert abs(trace[0]['panX'])>9000 if view.startswith("enemy") else abs(trace[0]['panX'])<1
 assert results['sha256']==sha(binary)
 wall=sorted(t['frameMs'] for t in trace)
 result=dict(n=len(trace),fps=round(1000/st.mean(wall),2),p50=st.median(wall),p95=wall[int(.95*len(wall))],p99=wall[int(.99*len(wall))],physicsMean=round(st.mean(t['physicsMs'] for t in trace),3),draws=data['canvasDrawCounts'],initialDebris=trace[0]['debris'],lastVisible=trace[-1]['previousVisibleWorkload'],panX=trace[0]['panX'],simSeconds=trace[-1]['simulationTime'],measuredDraws=data.get('combatMeasuredFlightDraws'),res=data.get('combatClientSize'),initialShips=trace[0]['ships'])
 results['views'][view]=result
 print(view,result,flush=True)
 (out/'summary.json').write_text(json.dumps(results,indent=1))
