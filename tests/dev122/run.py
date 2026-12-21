"""Run from the project root using existing SCons-built core .obj files."""
from pathlib import Path
import hashlib,json,os,re,shutil,subprocess,sys
sys.dont_write_bytecode=True
sys.path.insert(0,'tools')
from build import vc_environment
work=Path('build/armor_dev122/bench')
if not __debug__ or len(sys.argv)<4 or sys.argv[1] not in ("build","run"):
    raise SystemExit("Use assertions and specify build LABEL debug|release or run LABEL ...")
action,label=sys.argv[1:3]
assert re.fullmatch('[a-zA-Z0-9_-]+',label)
output=work/label
env=vc_environment() if action=="build" else dict(os.environ)
for key in ['TEMP','TMP','APPDATA','LOCALAPPDATA']:
    path=output/key
    path.mkdir(exist_ok=True,parents=True)
    env[key]=str(path.resolve())
exe=output/'armor.exe'
if action=='build':
    mode=sys.argv[3]
    assert mode in ('debug','release')
    src=work/'dev121' if '--baseline' in sys.argv else Path('src')
    objects=sorted((src/'core').glob(f'*.windows.template_{mode}.x86_64.obj'))
    assert any('systems.' in p.name for p in objects)
    def sig():
        return {p.name:hashlib.file_digest(p.open('rb'),'sha256').hexdigest() for p in objects}
    before=sig()
    cmd=['/nologo','/O2','/std:c++17',*(['/DTEST_DEV121'] if '--baseline' in sys.argv else []),'/EHsc','/MT','/utf-8','/DNOMINMAX','/Ithird_party','/I'+str(src),'/Isrc','tests/dev122/armor.cpp',
         '/Fo'+str(exe.with_suffix('.obj')),'/Fe'+str(exe),'/link','/OPT:REF','/INCREMENTAL:NO',*(['/LTCG'] if mode=='release' else []),*map(str,objects),
         'user32.lib','shell32.lib','advapi32.lib','winmm.lib','bcrypt.lib']
    rsp=exe.with_suffix('.rsp')
    rsp.write_text(' '.join(cmd))
    subprocess.run([shutil.which('cl.exe',path=env['PATH']),'@'+str(rsp)],env=env,check=True,timeout=180)
    assert sig()==before
    exe.with_suffix('.objects.json').write_text(json.dumps(before,indent=2))
elif action=='run':
    name,scenario,part,gun,ammo,seconds,distance,offset,angle,linger,*rest=sys.argv[3:]
    assert rest in ([],['verify'])
    assert re.fullmatch('[a-zA-Z0-9_-]+',name)
    if scenario=='ship':scenario=str(work/'ship.json')
    path=output/(name+'.jsonl')
    subprocess.run([str(exe),str(path),scenario,part,gun,ammo,seconds,distance,offset,angle,linger,*rest],env=env,check=True,timeout=450)
    print(path.read_text().splitlines()[-1])
