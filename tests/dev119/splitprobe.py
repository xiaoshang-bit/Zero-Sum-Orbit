"""Build only the external probe using the project's already-built Debug objects."""
from pathlib import Path
import hashlib,json,subprocess,sys,shutil,re
sys.dont_write_bytecode=True
sys.path.insert(0,'tools')
from build import vc_environment
out=Path('build/modules_dev119')
label=sys.argv[1]
assert re.fullmatch('[a-zA-Z0-9_-]{1,32}',label)
base=out/('splitprobe_'+label)
obj=sorted(Path('src/core').glob('*.windows.template_debug.x86_64.obj'))
assert obj
def signature():
    return {p.name:hashlib.file_digest(p.open('rb'),'sha256').hexdigest() for p in obj}
before=signature()
env=vc_environment()
temp=out/'splitprobe_temp';temp.mkdir(exist_ok=True)
env['TMP']=env['TEMP']=str(temp.resolve())
args=['/nologo','/std:c++17','/EHsc','/MT','/utf-8','/DNOMINMAX','/Ithird_party','/Isrc',str(Path('tests/dev119/splitprobe.cpp')),'/Fo'+str(base.with_suffix('.obj')),'/Fe'+str(base.with_suffix('.exe')),'/link','/OPT:REF','/INCREMENTAL:NO',*map(str,obj),'user32.lib','shell32.lib','advapi32.lib','winmm.lib','bcrypt.lib']
base.with_suffix('.rsp').write_text(' '.join(args))
subprocess.run([shutil.which('cl.exe',path=env['PATH']),'@'+str(base.with_suffix('.rsp'))],env=env,check=True)
assert signature()==before, 'Debug objects changed during linking. Retry when complete.'
base.with_suffix('.objects.json').write_text(json.dumps(before,indent=2))
subprocess.run([str(base.with_suffix('.exe')),str(base.with_suffix('.json')),*sys.argv[2:]],check=True)
doc=json.loads(base.with_suffix('.json').read_bytes())
summary={'passed':doc['passed'],'metrics':doc['metrics'], 'checks':{'cases':len(doc['cases']),'saveRestoreRoundTrips':len(doc['cases'])*2,'worlds':list(doc['metrics']),'method':'cut_fusion_structure on rotating engines, with and without mirroring, single and batched calls to split_disconnected. No projectile or impulse. Two full JSON save/restore roundtrips per case.','toleranceM':'max(1e-8, 6*positionUlpM)','velocityToleranceMS':1.e-7,'massToleranceKg':1.e-5},'exampleMirroredIncremental':{}}
summary['propulsion']=doc['propulsion']
summary['chipAggregation']={'cases':len(doc['chipAggregation']),'saveRestoreRoundTrips':len(doc['chipAggregation']),'geometryCellsToBodies':{test['variant']:[test['cutCells'],test['split']['fragmentBodies']] for test in doc['chipAggregation']},'maxResiduals':{field:max(abs(test[stage][field]) for test in doc['chipAggregation'] for stage in ('split','restored')) for field in ('centroidErrorM','relInertiaError','fragmentMassDeltaKg','totalMassDeltaKg','debrisVelocityDriftMS')}}
for test in doc['cases']:
    if test['incremental'] and test['mirrored'] and test['world']=='default':
        fields=('hulls','fragments','hullMassKg','fragmentMassKg')
        summary['exampleMirroredIncremental'][test['variant']]={'initialKg':test['initialKg'],'first':{key:test['first'][key] for key in fields},'afterRestoreAndSecondCut':{key:test['restoredSecond'][key] for key in fields}}
base.with_suffix('.summary.json').write_text(json.dumps(summary,indent=2),encoding='utf8')
