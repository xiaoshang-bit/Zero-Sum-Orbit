"""Run standalone old and new core probes. No installation or game data writes.
From project root, supply dev118 Release objects + headers under build/modules_dev119/bench/old/src/core.
Run python -B tests/dev119/legacy/run.py old and ... new with dev119 Debug objects available.
"""
from pathlib import Path
import json,sys,hashlib,subprocess,shutil
sys.dont_write_bytecode=True
sys.path.insert(0,'tools')
from build import vc_environment
here=Path('tests/dev119/legacy')
out=Path('build/modules_dev119/legacy')
old=sys.argv[1]=='old'
assert old or sys.argv[1]=='new'
src=Path('build/modules_dev119/bench/old/src') if old else Path('src')
tag='release' if old else 'debug'
objects=sorted((src/'core').glob(f'*.windows.template_{tag}.x86_64.obj'))
assert any('fusion_structure.' in p.name for p in objects)
def sig():
    return {p.name:hashlib.file_digest(p.open('rb'),'sha256').hexdigest() for p in objects}
before=sig()
env=vc_environment()
for k in ['TEMP','TMP','APPDATA','LOCALAPPDATA']:
    d=out/tag/k
    d.mkdir(exist_ok=True,parents=True)
    env[k]=str(d.resolve())
base=out/('make_old' if old else 'load_new')
cmd=['/nologo','/std:c++17','/EHsc','/MT','/utf-8','/DNOMINMAX','/Ithird_party','/I'+str(src),
     str(here/(base.name+'.cpp')),'/Fo'+str(base.with_suffix('.obj')),'/Fe'+str(base.with_suffix('.exe')),
     '/link','/OPT:REF','/INCREMENTAL:NO',*(['/LTCG'] if old else []),*map(str,objects),
     'user32.lib','shell32.lib','advapi32.lib','winmm.lib','bcrypt.lib']
base.with_suffix('.rsp').write_text(' '.join(cmd))
subprocess.run([shutil.which('cl.exe',path=env['PATH']),'@'+str(base.with_suffix('.rsp'))],env=env,check=True,timeout=160)
assert sig()==before
base.with_suffix('.objects.json').write_text(json.dumps(before,indent=2))
subprocess.run([str(base.with_suffix('.exe')),str(out)],check=True,env=env,timeout=25)
