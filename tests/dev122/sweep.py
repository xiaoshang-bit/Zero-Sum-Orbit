"""From project root: .venv/Scripts/python.exe -B tests/dev122/sweep.py"""
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode=True
sys.path.insert(0,'tools')
from build import vc_environment
root=Path.cwd()
out=root/'build/armor_dev122/sweep'
out.mkdir(parents=True,exist_ok=True)
env=vc_environment()
env.update(TEMP=str(out),TMP=str(out))
compiler=shutil.which('cl.exe',path=env['PATH'])
options=[compiler,'/nologo','/O2','/std:c++17','/EHsc','/MT','/utf-8','/DNOMINMAX','/fp:precise']
for include in ['src','third_party','third_party/clipper2/include']:
    options.append('/I'+str(root/include))
sources=['src/ui/shadow_union_backend.cpp','third_party/clipper2/src/clipper.engine.cpp','third_party/polypartition/polypartition.cpp']
subprocess.run(options+['/MP3','/c',*[str(root/s) for s in sources]],cwd=out,env=env,check=True,timeout=120)
subprocess.run(options+[str(root/'tests/dev122/sweep.cpp'),*[Path(s).stem+'.obj' for s in sources],'/Fe:sweep.exe'],cwd=out,env=env,check=True,timeout=120)
result=subprocess.run([str(out/'sweep.exe')],cwd=out,env=env,check=True,stdout=subprocess.PIPE,text=True,timeout=120)
rows=[json.loads(line) for line in result.stdout.splitlines()]
print(result.stdout)
evidence=dict(passed=True,samples=sum(row['samples'] for row in rows),cases=rows,
              sourceSHA256=hashlib.sha256((root/sources[0]).read_bytes()).hexdigest())
(out/'checks.json').write_text(json.dumps(evidence,indent=2)+'\n',encoding='utf8')
