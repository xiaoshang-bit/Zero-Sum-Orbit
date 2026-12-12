"""Verify archives and headless launches; visible GPU testing requires explicit opt-in."""
from pathlib import Path,PurePosixPath
import argparse,datetime,hashlib,json,os,stat,subprocess,sys,zipfile
from engine_log import classify_engine_log,has_passed_self_test
from project_layout import GAME_EXE

ROOT=Path(__file__).resolve().parents[1]

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()

def extract(archive,destination):
    destination.mkdir(parents=True,exist_ok=True);boundary=destination.resolve()
    with zipfile.ZipFile(archive) as source:
        for member in source.infolist():
            name=PurePosixPath(member.filename.replace('\\','/'))
            if name.is_absolute() or '..' in name.parts or any(':' in part for part in name.parts):raise RuntimeError('Unsafe archive path')
            target=(boundary/str(name)).resolve()
            if not target.is_relative_to(boundary) or stat.S_ISLNK(member.external_attr>>16):raise RuntimeError('Unsafe archive target')
        source.extractall(boundary)
    manifests=list(boundary.glob('*/PACKAGE_MANIFEST.json'))
    if len(manifests)!=1:raise RuntimeError('Expected one package manifest')
    package=manifests[0].parent;manifest=json.loads(manifests[0].read_text(encoding='utf-8'))
    for name,expected in manifest['files'].items():
        target=package/name
        if target.stat().st_size!=expected['bytes'] or sha(target)!=expected['sha256']:raise RuntimeError('Extracted file mismatch: '+name)
    return package

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument('--source-build',action='store_true')
    parser.add_argument('--manifest',default='dist/PACKAGES.json',help='Artifact manifest within dist; permits separate diagnostic candidate verification')
    parser.add_argument('--gpu-test',action='store_true',help='Explicitly run a visible GPU benchmark; do not use while the system-freeze investigation remains unresolved.')
    args=parser.parse_args()
    stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
    destination=ROOT/'build/package_verification'/stamp;destination.mkdir(parents=True,exist_ok=True)
    manifest_path=(ROOT/args.manifest).resolve()
    if not manifest_path.is_relative_to((ROOT/'dist').resolve()) or not manifest_path.name.startswith('PACKAGES'):parser.error('--manifest must identify a PACKAGES manifest inside dist')
    packages=json.loads(manifest_path.read_text(encoding='utf8'))
    final_report=ROOT/'dist'/(manifest_path.stem.replace('PACKAGES','PACKAGE_VERIFICATION',1)+'.json')
    report={'utc':stamp,'status':'running','packages':packages,'steps':[],'passed':False,
            'platformDiagnostics':[],'passedWithPlatformDiagnostics':False,
            'headlessValidation':'running',
            'gpuValidation':{'status':'not_run','requested':args.gpu_test,
                             'reason':'Visible GPU tests require explicit --gpu-test; headless checks do not establish graphics stability.'}}
    report_path=destination/'verification.json'
    def run(name,command,cwd,environment=None):
        log=destination/(name+'.log')
        with log.open('w',encoding='utf8') as output:
            result=subprocess.run(command,cwd=cwd,env=environment,stdout=output,stderr=subprocess.STDOUT,text=True,encoding='utf8',errors='replace')
        content=log.read_text(encoding='utf8',errors='replace')
        classified=classify_engine_log(content)
        self_test_verified='self_test' not in name or has_passed_self_test(content)
        passed=result.returncode==0 and not classified['engineErrors'] and self_test_verified
        step={'name':name,'passed':passed,'exitCode':result.returncode,'log':str(log.relative_to(ROOT)),
              'engineErrors':classified['engineErrors'],'platformDiagnostics':classified['platformDiagnostics'],
              'passedWithPlatformDiagnostics':passed and bool(classified['platformDiagnostics'])}
        if 'self_test' in name:step['selfTestReportVerified']=self_test_verified
        report['steps'].append(step)
        report['platformDiagnostics'].extend({'step':name,**item} for item in classified['platformDiagnostics'])
        if not passed:
            report['status']='failed'
            if report['headlessValidation']=='running':report['headlessValidation']='failed'
        report_path.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8');print(json.dumps(step),flush=True)
        if not passed:
            final_report.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
            raise RuntimeError('Package verification failed: '+name)
    extracted={}
    for kind,entry in packages.items():
        archive=ROOT/entry['path']
        if sha(archive)!=entry['sha256']:raise RuntimeError('Archive hash mismatch: '+kind)
        extracted[kind]=extract(archive,destination/kind)
        print(json.dumps({'extracted':kind,'manifestVerified':True}),flush=True)
    windows=extracted['windows'];environment=os.environ.copy();environment['APPDATA']=str(destination/'userdata');environment['LOCALAPPDATA']=str(destination/'localdata')
    game=windows/GAME_EXE
    if not game.is_file() and windows.name=='MoonFlight':game=windows/'MoonFlight.exe'
    run('windows_self_test',[str(game),'--headless','--log-file',str(destination/'windows_engine.log'),'--quit-after','5','--','--self-test'],windows,environment)
    if args.source_build:
        source=extracted['source']
        run('offline_setup',[sys.executable,'tools/setup.py'],source)
        run('clean_debug_build',[sys.executable,'tools/build.py','--target','template_debug','--jobs','2'],source)
        run('source_import',[sys.executable,'tools/run.py','--headless','--import-assets'],source)
        run('source_self_test',[sys.executable,'tools/run.py','--headless','--self-test','--frames','5'],source)
    report['headlessValidation']='passed'
    if args.gpu_test:
        report['gpuValidation']={'status':'running','requested':True,'scope':'One-second visible benchmark; not a system-stability acceptance test.'}
        report_path.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
        try:
            run('windows_benchmark',[sys.executable,str(windows/'tools/benchmark.py'),'--seconds','1','--resolutions','1280x720','--repeat','1'],windows)
        except Exception:
            report['gpuValidation']['status']='failed';report['status']='failed'
            report_path.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8')
            raise
        report['gpuValidation']['status']='passed'
    report['status']='passed';report['passed']=True;report['passedWithPlatformDiagnostics']=bool(report['platformDiagnostics']);report['sourceBuildVerified']=args.source_build;report_path.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8');final_report.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf8');print('PACKAGE_VERIFICATION_PASSED '+str(report_path),flush=True)

    # Only a verified current delivery in the opted-in maintainer checkout may publish.
    if (ROOT / ".git").is_dir():
        from github_sync import enabled, sync, verification_path
        if enabled() and final_report == verification_path():
            sync()

if __name__=='__main__':main()
