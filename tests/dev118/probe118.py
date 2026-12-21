"""Build only the external probe using the project's already-built Debug objects."""
from pathlib import Path
import hashlib,json,subprocess,sys,shutil,re
sys.dont_write_bytecode=True
sys.path.insert(0,'tools')
from build import vc_environment
out=Path('build/truss_dev118')
label=sys.argv[1]
assert re.fullmatch('[a-zA-Z0-9_-]{1,32}',label)
base=out/('probe118_'+label)
obj=sorted((out/'probe118old' if label.startswith('dev117') else Path('src/core')).glob('*.windows.template_debug.x86_64.obj'))
assert obj
def signature():
    return {p.name:hashlib.file_digest(p.open('rb'),'sha256').hexdigest() for p in obj}
before=signature()
env=vc_environment()
temp=out/'probe118_temp';temp.mkdir(exist_ok=True)
env['TMP']=env['TEMP']=str(temp.resolve())
args=['/nologo','/std:c++17','/EHsc','/MT','/utf-8','/DNOMINMAX','/Ithird_party','/Isrc',str(out/'probe118.cpp'),'/Fo'+str(base.with_suffix('.obj')),'/Fe'+str(base.with_suffix('.exe')),'/link','/OPT:REF','/INCREMENTAL:NO',*map(str,obj),'user32.lib','shell32.lib','advapi32.lib','winmm.lib','bcrypt.lib']
base.with_suffix('.rsp').write_text(' '.join(args))
subprocess.run([shutil.which('cl.exe',path=env['PATH']),'@'+str(base.with_suffix('.rsp'))],env=env,check=True)
assert signature()==before, 'Debug objects changed during linking. Retry when complete.'
base.with_suffix('.objects.json').write_text(json.dumps(before,indent=2))
subprocess.run([str(base.with_suffix('.exe')),str(base.with_suffix('.json')),*sys.argv[2:]],check=True)
subprocess.run([sys.executable,str(out/'probe118_metrics.py'),str(base.with_suffix('.json'))],check=True)
