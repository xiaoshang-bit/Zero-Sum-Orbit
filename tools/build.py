"""Build in an explicit VS 2022 x64 / Windows SDK environment, not ambient cl.exe."""
from pathlib import Path
import argparse, hashlib, json, os, re, subprocess, sys, shutil

ROOT = Path(__file__).resolve().parents[1]

def synchronize_version():
    """Use project.godot as the one version source for every native surface."""
    project=(ROOT/'godot/project.godot').read_text(encoding='utf-8')
    match=re.search(r'^config/version=("[^"\r\n]+")$',project,re.MULTILINE)
    if not match:raise RuntimeError('Missing project config/version')
    version=json.loads(match.group(1))
    if not re.fullmatch(r'[A-Za-z0-9._+\-]{1,80}',version):raise RuntimeError('Invalid native application version')
    title=re.search(r'^config/name=("[^"\r\n]+")$',project,re.MULTILINE)
    if not title:raise RuntimeError('Missing project config/name')
    name=json.loads(title.group(1))
    header=ROOT/'src/core/version.hpp'
    content='#pragma once\n// Generated from godot/project.godot by tools/build.py.\nnamespace moonflight {\ninline constexpr const char* APP_NAME = '+json.dumps(name,ensure_ascii=False)+';\ninline constexpr const char* APP_VERSION = '+json.dumps(version)+';\n}\n'
    if not header.is_file() or header.read_text(encoding='utf-8')!=content:header.write_text(content,encoding='utf-8')
    return version
def vc_environment():
    installer=Path(os.environ.get('ProgramFiles(x86)',r'C:\Program Files (x86)'))/'Microsoft Visual Studio/Installer/vswhere.exe'
    result=subprocess.run([str(installer),'-latest','-version','[17.0,18.0)','-requires','Microsoft.VisualStudio.Component.VC.Tools.x86.x64','-property','installationPath'],capture_output=True,text=True,check=True)
    directory=Path(result.stdout.strip())
    script=directory/'VC/Auxiliary/Build/vcvars64.bat'
    if not script.is_file():raise RuntimeError('VS 2022 x64 tools not found')
    # Fixed trusted command: paths come from vswhere, no user data or shell-built deletion.
    command=f'call "{script}" 10.0.26100.0 >nul && set'
    result=subprocess.run(f'cmd.exe /u /d /s /c "{command}"',capture_output=True,text=True,encoding='utf-16-le',errors='replace')
    if result.returncode:
        raise RuntimeError('VS environment initialization failed: '+result.stdout+' '+result.stderr)
    environment={key.upper():value for key,value in os.environ.items()}
    for line in result.stdout.splitlines():
        if '=' in line:
            key,value=line.split('=',1)
            if key:environment[key.upper()]=value
    environment['PYTHONIOENCODING']='utf-8'
    # Keep the temporary compiler files in the writable project.
    temp=ROOT/'build/tmp';temp.mkdir(parents=True,exist_ok=True)
    environment['TMP']=str(temp);environment['TEMP']=str(temp)
    return environment

def build_runtime_probe(environment):
    """Build the independent Windows observer with the same validated toolchain."""
    source=ROOT/'tools/probe/runtime_probe.cpp'
    if not source.is_file():raise RuntimeError('Runtime probe source missing: '+str(source))
    compiler=shutil.which('cl.exe',path=environment.get('PATH',''))
    if not compiler:raise RuntimeError('VS 2022 x64 compiler not found for runtime probe')
    directory=ROOT/'build/probe';directory.mkdir(parents=True,exist_ok=True)
    executable=ROOT/'godot/bin/MoonFlightProbe.exe';executable.parent.mkdir(parents=True,exist_ok=True)
    flags=['/nologo','/std:c++17','/O2','/MT','/utf-8','/EHsc','/W4','/WX','/DUNICODE','/D_UNICODE','/I'+str(ROOT/'third_party')]
    inputs=[source,ROOT/'third_party/nlohmann/json.hpp',Path(__file__)]
    inputs.extend(path for path in sorted(source.parent.rglob('*')) if path.suffix.lower() in {'.h','.hpp'})
    fingerprint=hashlib.sha256(json.dumps({
        'compiler':compiler,'compilerMtime':Path(compiler).stat().st_mtime_ns,
        'flags':flags,'libraries':['Psapi.lib'],'subsystem':'CONSOLE',
        'sdk':environment.get('WINDOWSSDKVERSION'),'toolset':environment.get('VCTOOLSVERSION'),
        'inputs':{str(path.relative_to(ROOT)):hashlib.sha256(path.read_bytes()).hexdigest() for path in inputs},
    },sort_keys=True).encode()).hexdigest()
    stamp=directory/'fingerprint.json'
    if executable.is_file() and stamp.is_file():
        try:
            cached=json.loads(stamp.read_text(encoding='utf-8'))
            if cached.get('inputsSHA256')==fingerprint and cached.get('executableSHA256')==hashlib.sha256(executable.read_bytes()).hexdigest():
                print('Runtime probe is current: '+str(executable),flush=True)
                return
        except (ValueError,OSError):pass
    command=[compiler,*flags,str(source),'/Fe:'+str(executable),'/Fo:'+str(directory/'runtime_probe.obj'),'/link','/SUBSYSTEM:CONSOLE','Psapi.lib']
    subprocess.run(command,cwd=ROOT,env=environment,check=True)
    stamp.write_text(json.dumps({'inputsSHA256':fingerprint,'executableSHA256':hashlib.sha256(executable.read_bytes()).hexdigest()},indent=2),encoding='utf-8')
    print('Runtime probe built: '+str(executable),flush=True)

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--target',choices=['template_debug','template_release'],default='template_debug')
    parser.add_argument('--jobs',type=int,default=4)
    parser.add_argument('--core-test',action='store_true')
    parser.add_argument('--release-core',action='store_true',help='Verify the core with the exported Release optimization flags')
    parser.add_argument('--test',default='',help='Optional test executable name, e.g. test_systems')
    args=parser.parse_args();synchronize_version();env=vc_environment()
    if args.core_test:
        paths=sorted((ROOT/'src/core').glob('*.cpp'))
        tests=list((ROOT/'tests').glob('test_*.cpp'))
        if args.test:tests=[test for test in tests if test.stem==args.test]
        if not tests:raise RuntimeError('No matching C++ tests')
        compiler=shutil.which('cl.exe',path=env.get('PATH',''))
        librarian=shutil.which('lib.exe',path=env.get('PATH',''))
        if not compiler or not librarian:raise RuntimeError('VS 2022 x64 tools not found in configured environment')
        flags=['/nologo','/std:c++17','/EHsc','/utf-8','/fp:precise','/O2','/MD','/I'+str(ROOT/'src'),'/I'+str(ROOT/'third_party')]
        if args.release_core:flags+=['/DNDEBUG','/GL','/Ob3','/Gw']
        # Compile the shared core once. Source/header/toolchain hashes prevent an
        # old object from turning an edited implementation into a false pass.
        core_dir=ROOT/'build/tests'/('core_release' if args.release_core else 'core');core_dir.mkdir(parents=True,exist_ok=True)
        inputs=[*[p for p in sorted((ROOT/'src/core').rglob('*')) if p.suffix in {'.cpp','.hpp','.h','.inc'}],ROOT/'third_party/nlohmann/json.hpp',Path(__file__)]
        fingerprint=hashlib.sha256(json.dumps({'compiler':compiler,'compilerMtime':Path(compiler).stat().st_mtime_ns,'flags':flags,'sdk':env.get('WINDOWSSDKVERSION'),'toolset':env.get('VCTOOLSVERSION'),'inputs':{str(p.relative_to(ROOT)):hashlib.sha256(p.read_bytes()).hexdigest() for p in inputs}},sort_keys=True).encode()).hexdigest()
        stamp=core_dir/'fingerprint.txt';library=core_dir/'moonflight_test_core.lib'
        if not library.is_file() or not stamp.is_file() or stamp.read_text()!=fingerprint:
            subprocess.run([compiler,*flags,'/MP'+str(args.jobs),'/c',*[str(p) for p in paths],'/Fo:'+str(core_dir)+'\\'],cwd=ROOT,env=env,check=True)
            subprocess.run([librarian,'/nologo','/OUT:'+str(library),*[str(core_dir/(p.stem+'.obj')) for p in paths]],cwd=ROOT,env=env,check=True)
            stamp.write_text(fingerprint)
        for test in tests:
            # Normal and LTCG runners may run concurrently. Keep both the test
            # object and executable private to their optimization mode.
            exe=(ROOT/'build/tests/release_executables'/f'{test.stem}.exe') if args.release_core else ROOT/'build'/f'{test.stem}.exe'
            object_dir=ROOT/'build/tests'/('release_'+test.stem if args.release_core else test.stem)
            exe.parent.mkdir(parents=True,exist_ok=True)
            object_dir.mkdir(parents=True,exist_ok=True)
            # Release flags apply to the core library. Test assertions must
            # remain active so a successful executable actually checks behavior.
            test_flags=[flag for flag in flags if flag!='/DNDEBUG']+['/UNDEBUG']
            cmd=[compiler,*test_flags,str(test.relative_to(ROOT)),str(library),'/Fe:'+str(exe),'/Fo:'+str(object_dir)+'\\']
            if args.release_core:cmd+=['/link','/LTCG']
            subprocess.run(cmd,cwd=ROOT,env=env,check=True)
            subprocess.run([str(exe),str(ROOT/'godot/data')],cwd=ROOT,env=env,check=True)
    else:
        venv_python=ROOT/'.venv/Scripts/python.exe'
        python=venv_python
        if not venv_python.is_file() or subprocess.run([str(venv_python),'-c','import SCons.Script'],cwd=ROOT,env=env,capture_output=True).returncode!=0:
            python=Path(sys.executable)
            site_packages=str(ROOT/'.venv/Lib/site-packages')
            existing=env.get('PYTHONPATH','')
            env['PYTHONPATH']=site_packages+(os.pathsep+existing if existing else '')
        cmd=[str(python),'-m','SCons',f'-j{args.jobs}',f'target={args.target}']
        subprocess.run(cmd,cwd=ROOT,env=env,check=True)
        build_runtime_probe(env)

if __name__=='__main__':main()
