"""Prepare the bundled offline build tools without changing system installations."""
from pathlib import Path
import argparse,hashlib,json,os,shutil,subprocess,sys,venv

ROOT=Path(__file__).resolve().parents[1]

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--engine',type=Path);args=parser.parse_args()
    if sys.version_info<(3,9):raise RuntimeError('Python 3.9 or newer is required; verified with Python 3.12')
    runtime=ROOT/'tools/runtime/Godot.exe';runtime.parent.mkdir(parents=True,exist_ok=True)
    if args.engine:
        source=args.engine.resolve()
        if not source.is_file():raise FileNotFoundError(source)
        if source!=runtime.resolve():shutil.copy2(source,runtime)
    if not runtime.is_file():raise RuntimeError('Provide the matching Godot 4.7.2 executable using --engine PATH')
    manifest_file=ROOT/'docs/build_manifest.json'
    if not manifest_file.is_file():manifest_file=ROOT/'tools/engine_version.json'
    manifest=json.loads(manifest_file.read_text(encoding='utf-8-sig'))
    expected=manifest['files']['tools\\runtime\\Godot.exe']['sha256']
    if hashlib.sha256(runtime.read_bytes()).hexdigest()!=expected:raise RuntimeError('Engine hash does not match the verified Godot 4.7.2 build')
    (runtime.parent/'_sc_').touch(exist_ok=True)
    environment=os.environ.copy();temporary=ROOT/'build/tmp';temporary.mkdir(parents=True,exist_ok=True)
    environment['TMP']=str(temporary);environment['TEMP']=str(temporary)
    environment['PYTHONIOENCODING']='utf-8'
    python=ROOT/'.venv/Scripts/python.exe'
    if not python.is_file():venv.EnvBuilder(with_pip=False).create(ROOT/'.venv')
    # Keep ensurepip's wheel extraction inside this project as well. Separating
    # it from venv creation also repairs a previously interrupted installation.
    subprocess.run([str(python),'-m','ensurepip','--upgrade','--default-pip'],check=True,env=environment)
    wheel=ROOT/'third_party/scons-4.9.1-py3-none-any.whl'
    subprocess.run([str(python),'-m','pip','install','--no-index','--no-deps',str(wheel)],check=True,env=environment)
    print('Offline tools ready. Build with: python tools/build.py --target template_debug --jobs 2')

if __name__=='__main__':main()
