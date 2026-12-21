from pathlib import Path
import sys,shutil,subprocess
sys.dont_write_bytecode=True
sys.path.insert(0,'tools')
from build import vc_environment
out=Path('build/truss_dev118')
env=vc_environment()
temp=out/'probe118fusion_temp';temp.mkdir(exist_ok=True)
env['TMP']=env['TEMP']=str(temp.resolve())
base=['/nologo','/std:c++17','/EHsc','/MT','/utf-8','/DNOMINMAX','/Ithird_party','/Isrc','/O1']
cl=shutil.which('cl.exe',path=env['PATH'])
objs=[]
for name in ['fusion_structure','fusion_geometry','probe118fusion']:
    if name!='probe118fusion':
        debug=Path('src/core')/(name+'.windows.template_debug.x86_64.obj')
        assert debug.exists()
        objs.append(str(debug))
        continue
    src=out/(name+'.cpp')
    obj=out/('probe118fusion_'+name+'.obj')
    if not obj.exists() or obj.stat().st_mtime < src.stat().st_mtime:
        subprocess.run([cl,*base,'/c',str(src),'/Fo'+str(obj)],env=env,check=True)
    objs.append(str(obj))
subprocess.run([cl,*base,*objs,'/Fe'+str(out/'probe118fusion.exe'),'/link','/OPT:REF','/INCREMENTAL:NO'],env=env,check=True)
subprocess.run([str(out/'probe118fusion.exe')],check=True)
