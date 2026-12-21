"""Create local development deliverables and verify every archived member."""
from pathlib import Path
import argparse,datetime,hashlib,json,re,shutil,tempfile,zipfile
from project_layout import GAME_EXE, GAME_NAME, GAME_PCK, standalone_executable,allowed_export_directory

ROOT=Path(__file__).resolve().parents[1]

def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()

def write_zip(destination,files,prefix=''):
    manifest={}
    with zipfile.ZipFile(destination,'w',zipfile.ZIP_DEFLATED,compresslevel=6) as archive:
        for path,relative in sorted(files,key=lambda item:item[1]):
            archive.write(path,prefix+relative)
            manifest[relative]={'bytes':path.stat().st_size,'sha256':sha(path)}
        archive.writestr(prefix+'PACKAGE_MANIFEST.json',json.dumps({'createdUTC':datetime.datetime.now(datetime.timezone.utc).isoformat(),'status':'development; tested hardware and scope are recorded in bundled validation reports','files':manifest},ensure_ascii=False,indent=2))
    with zipfile.ZipFile(destination) as archive:
        bad=archive.testzip()
        if bad:raise RuntimeError('Archive CRC failure: '+bad)
        for relative,info in manifest.items():
            if hashlib.sha256(archive.read(prefix+relative)).hexdigest()!=info['sha256']:raise RuntimeError('Archive content mismatch: '+relative)
    return {'path':str(destination.relative_to(ROOT)),'bytes':destination.stat().st_size,'sha256':sha(destination),'members':len(manifest)+1}

def main():
    parser=argparse.ArgumentParser();parser.add_argument('--source',action='store_true')
    parser.add_argument('--windows-dir',default='',help='Export directory inside project/dist or the configured runtime directory; defaults to the current runtime')
    parser.add_argument('--tag',default='',help='Separate artifact suffix, e.g. stability-candidate1; preserves previous packages')
    args=parser.parse_args()
    if args.tag and not re.fullmatch(r'[A-Za-z0-9_\-\u4e00-\u9fff]{1,48}',args.tag):parser.error('--tag must contain 1..48 letters, digits, Chinese characters, underscores or hyphens')
    suffix='_'+args.tag if args.tag else ''
    windows=(ROOT/args.windows_dir).resolve() if args.windows_dir else standalone_executable(ROOT).parent.resolve()
    if not allowed_export_directory(ROOT,windows):parser.error('--windows-dir must be inside project/dist or exactly the configured runtime directory')
    exe=windows/GAME_EXE
    if not (windows/GAME_PCK).is_file() or not exe.is_file():raise RuntimeError('Export the Release executable first')
    if not (windows/'MoonFlightProbe.exe').is_file():raise RuntimeError('Export is missing MoonFlightProbe.exe; rebuild the native target and export again')
    if not windows.is_relative_to((ROOT/'dist').resolve()):
        # Enrich a private package staging copy, leaving the sorted runtime intact.
        staging_root=ROOT/'build';staging_root.mkdir(parents=True,exist_ok=True)
        with tempfile.TemporaryDirectory(prefix='package_staging_',dir=staging_root) as temporary:
            staged=Path(temporary)/GAME_NAME
            shutil.copytree(windows,staged)
            create_packages(args,staged,suffix)
        return
    create_packages(args,windows,suffix)


def create_packages(args,windows,suffix):
    legal=windows/'LICENSES';legal.mkdir(parents=True,exist_ok=True)
    for source,name in [(ROOT/'third_party/nlohmann/LICENSE.MIT','nlohmann-json-MIT.txt'),(ROOT/'third_party/godot-cpp/LICENSE.md','godot-cpp-MIT.txt'),(ROOT/'godot/assets/fonts/OFL.txt','NotoSansSC-OFL.txt'),(ROOT/'build/userdata/MoonFlightCPP/Godot-LICENSE.txt','Godot-MIT.txt'),(ROOT/'build/userdata/MoonFlightCPP/Godot-third-party.json','Godot-third-party.json')]:
        if not source.is_file():raise RuntimeError('Run native --self-test to collect licenses: '+str(source))
        shutil.copy2(source,legal/name)
    for document in ('LICENSE', 'NOTICE'):
        shutil.copy2(ROOT/'third_party/webview2'/(document+'.txt'),legal/('WebView2-'+document+'.txt'))
    for folder,name in [('clipper2','Clipper2-Boost-1.0.txt'),('polypartition','PolyPartition-MIT.txt')]:
        source=ROOT/'third_party'/folder/'LICENSE'
        if (ROOT/'third_party'/folder).is_dir():
            if not source.is_file():raise RuntimeError('Missing vendored dependency license: '+str(source))
            shutil.copy2(source,legal/name)
    for source,name in [(ROOT/'docs/使用说明.md','使用说明.md'),(ROOT/'docs/HTML_UI_还原对照.md','HTML_UI_还原对照.md'),(ROOT/'docs/性能记录.md','性能记录.md'),(ROOT/'docs/自动探针说明.md','自动探针说明.md'),(ROOT/'docs/build_manifest.json','BUILD_MANIFEST.json')]:shutil.copy2(source,windows/name)
    if (ROOT/'docs/F3开发诊断面板.md').is_file():shutil.copy2(ROOT/'docs/F3开发诊断面板.md',windows/'F3开发诊断面板.md')
    # Keep update history with the project, not beside the game executable.
    notes=windows/'docs'
    notes.mkdir(exist_ok=True)
    for source in (ROOT/'docs').glob('STATUS*.md'):
        content=source.read_text(encoding='utf-8').replace('](validation/','](../validation/')
        (notes/source.name).write_text(content,encoding='utf-8')
    # The source archive keeps historical QA. Ship just this build's evidence
    # with Windows, so previous screenshots do not dwarf the game itself.
    verification=json.loads((ROOT/'docs/build_manifest.json').read_text(encoding='utf8'))['currentBuild']['verification']
    evidence=(ROOT/verification).resolve().parent
    if evidence.parent!=(ROOT/'docs/validation').resolve() or not evidence.is_dir():
        raise RuntimeError('Current build verification directory missing: '+str(evidence))
    shutil.copytree(evidence,windows/'validation'/evidence.name,dirs_exist_ok=True)
    performance=windows/'tools';performance.mkdir(exist_ok=True)
    for name in ['benchmark.py','collect_environment.py','engine_log.py']:shutil.copy2(ROOT/'tools'/name,performance/name)
    files=[(p,p.relative_to(windows).as_posix()) for p in windows.rglob('*') if p.is_file() and p.suffix.lower() not in {'.pdb','.lib','.exp'} and (p.suffix.lower()!='.log' or p.relative_to(windows).parts[0]=='validation')]
    files=[(p,name) for p,name in files if not (p.parent==windows and p.match('STATUS*.md'))
           and (not name.startswith('validation/') or name.startswith('validation/'+evidence.name+'/'))]
    (ROOT/'dist').mkdir(parents=True,exist_ok=True)
    result={'windows':write_zip(ROOT/f'dist/{GAME_NAME}_CXX_开发版_Windows_x64{suffix}.zip',files,GAME_NAME+'/')}
    if args.source:
        # Explicit roots prevent personal settings, caches, VCS state and user saves
        # from entering the offline source bundle.
        paths=[]
        # Keep the exact atlas inputs for offline reprojection. None of these
        # camera images or raw survey maps are required in the Windows export.
        fields={p.stem for p in (ROOT/'godot/data/orbit').glob('*.orb')}
        bake_inputs=set()
        manifest=ROOT/'reference/atlas/inputs.json'
        if fields:
            inputs=json.loads(manifest.read_text(encoding='utf8'))
            if fields!=set(inputs['fields']):raise RuntimeError('Baked body list differs from atlas input manifest')
            paths.append((manifest,manifest.relative_to(ROOT).as_posix()))
            for rel,digest in inputs['sources'].items():
                path=(ROOT/rel).resolve()
                if path.parent==(ROOT/'godot/assets/planets'):
                    bake_inputs.add(path.name)
                elif path.is_relative_to(manifest.parent):
                    paths.append((path,path.relative_to(ROOT).as_posix()))
                else:raise RuntimeError('Invalid atlas input path: '+rel)
                if sha(path)!=digest:raise RuntimeError('Atlas source has changed: '+rel)
        for folder in ['src','tests','docs','godot','tools','third_party/godot-cpp','third_party/nlohmann','third_party/clipper2','third_party/polypartition']:
            base=ROOT/folder
            for p in base.rglob('*'):
                if not p.is_file():continue
                relative=p.relative_to(ROOT);parts=set(relative.parts)
                if fields and relative.parts[:3]==('godot','assets','planets'):
                    name=p.name.removesuffix('.import')
                    if name.endswith('.png') and name not in bake_inputs:continue
                if parts.intersection({'.git','.github','.godot','__pycache__','bin','gen','editor_data'}):continue
                # Exclude saves created by the editor or by local captures.
                # Versioned fixtures in tests/legacy_dev64 are intentional.
                if relative.parts[:2]==('tools','runtime') and relative.parts[2] in {'Data','diagnostics'}:continue
                if relative.parts[:2]==('docs','validation') and p.name.endswith('.save.json'):continue
                if p.suffix.lower() in {'.obj','.os','.lib','.exp','.pdb','.pyc','.cache','.tmp'}:continue
                if p.suffix.lower()=='.log' and relative.parts[:2]!=('docs','validation'):continue
                if p.name.startswith('.sconsign'):continue
                if p.name=='WORK_STATE.md' or p.name.startswith('project.godot.bak-'):continue
                paths.append((p,relative.as_posix()))
        for relative in ['README.md','START_HERE.md','DEVELOPMENT_PLAN.md','SConstruct','.gitignore','third_party/scons-4.9.1-py3-none-any.whl','build/extension_api.json','build/gdextension_interface.json']:
            paths.append((ROOT/relative,relative))
        for p in (ROOT/'build/export_templates').iterdir():
            if p.is_file():paths.append((p,p.relative_to(ROOT).as_posix()))
        for p in legal.iterdir():
            if p.is_file():paths.append((p,'LICENSES/'+p.name))
        for p in (ROOT/'reference/html/data').glob('*.json'):
            paths.append((p,p.relative_to(ROOT).as_posix()))
        for relative in ['reference/html/src/main.js','reference/html/src/template.html','reference/html/src/styles.css','reference/partpacks/rcs_sample/part.partpack.json']:
            if (ROOT/relative).is_file():paths.append((ROOT/relative,relative))
        # The offline Windows build needs the SDK header and the x64 static loader.
        for name in ('WebView2.h','WebView2LoaderStatic.lib','LICENSE.txt','NOTICE.txt'):
            relative='third_party/webview2/'+name
            paths.append((ROOT/relative,relative))
        unique={relative:path for path,relative in paths}
        result['source']=write_zip(ROOT/f'dist/{GAME_NAME}_CXX_完整离线源码_开发版{suffix}.zip',[(path,relative) for relative,path in unique.items()],GAME_NAME+'_CPP_Godot_4_7_2/')
    (ROOT/f'dist/PACKAGES{suffix}.json').write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps(result,ensure_ascii=False,indent=2))

if __name__=='__main__':main()
