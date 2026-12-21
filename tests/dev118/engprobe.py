"""Standalone laboratory driver, using the completed dev118 Debug objects only.
Run from _build_stage_dev62: python build/truss_dev118/engprobe.py label [case-substring]
Created files stay in build/truss_dev118 and nothing is installed or patched.
"""
from pathlib import Path
import hashlib, json, re, shutil, subprocess, sys
sys.dont_write_bytecode = True
sys.path.insert(0, 'tools')
from build import vc_environment

out = Path('build/truss_dev118')
label = sys.argv[1]
assert re.fullmatch('[a-zA-Z0-9_-]{1,32}', label)
base = out/('engprobe_'+label)
objects = sorted(Path('src/core').glob('*.windows.template_debug.x86_64.obj'))
assert any(p.name.startswith('fusion_structure.') for p in objects), 'Missing current Debug objects'

def signature():
    result = {}
    for p in objects:
        with p.open('rb') as f:
            result[p.name] = hashlib.file_digest(f, 'sha256').hexdigest()
    return result

before = signature()
env = vc_environment()
temp = out/'engprobe_temp'
temp.mkdir(exist_ok=True)
env['TMP'] = env['TEMP'] = str(temp.resolve())
args = ['/nologo','/std:c++17','/EHsc','/MT','/utf-8','/DNOMINMAX','/Ithird_party','/Isrc',
        str(out/'engprobe.cpp'),'/Fo'+str(base.with_suffix('.obj')),'/Fe'+str(base.with_suffix('.exe')),
        '/link','/OPT:REF','/INCREMENTAL:NO',*map(str,objects),
        'user32.lib','shell32.lib','advapi32.lib','winmm.lib','bcrypt.lib']
base.with_suffix('.rsp').write_text(' '.join(args))
subprocess.run([shutil.which('cl.exe',path=env['PATH']),'@'+str(base.with_suffix('.rsp'))],env=env,check=True)
assert signature() == before, 'Debug objects changed while linking'
base.with_suffix('.objects.json').write_text(json.dumps(before,indent=2))
subprocess.run([str(base.with_suffix('.exe')),str(base.with_suffix('.json')),*sys.argv[2:]],check=True)
cases = json.loads(base.with_suffix('.json').read_bytes())
metrics = {}
failures = []
for name, record in cases.items():
    final = record["final"]
    p = record["parameters"]
    summary = {k:v for k,v in final.items() if k != 'parts'}
    summary.update({k:record[k] for k in ('firstCutS','firstSplitS','peakBodies','peakFragments')})
    summary["input"] = {k:v for k,v in p.items() if k not in ('blueprint','sourceBlueprint')}
    summary["engine"] = p['blueprint']['parts'][0]['typeId']
    summary["untrackedKg"] = final["removedKg"] - final["fragmentKg"]
    summary["depositedJ"] = sum(e.get("depositedEnergyJ",0.) for e in record['events']) + final.get('laser',{}).get('absorbedJ',0.)
    summary["checks"] = checks = {
        'contactEnergyBound': 0. < summary['depositedJ'] <= final['sourceJ'] + 1e-6,
        'noWholePartDestruction': final['destroyed'] == 0 and not any(e.get('type') == 'part-breakup' for e in record['events']),
        'disjointIslands': bool(final['parts']) and all(part['islands']==1 and not part.get('cppFusionSplitPending') for part in final['parts']),
        'noDetachedThrust': all(part['factor']==0 for part in final['parts'] if part.get('cppFusionDetached')),
        'noRegrowth': all(a['removedKg'] <= b['removedKg'] + 1e-6 for a,b in zip(record['samples'],record['samples'][1:])),
    }
    if name.endswith('-split') or name == 'z-block':
        checks['separated'] = final['contacts'] > 1 and final['detached'] >= 1 and final['bodies'] >= 2 and final['factor']==0 and record['peakFragments'] > 0
    elif name.endswith('-vessel'):
        checks['localFeedDamage'] = 0 < final['factor'] < 1 and final['vessels'] > 0 and 'leakCheckKg' in final
    elif name == 'z-graze':
        checks['localizedWearOnly'] = final['contacts']==1 and final['opened']==0 and record['firstCutS']<0 and 0 < final['factor'] < 1
    elif name == 'z-repeat':
        checks['recontact'] = final['contacts'] > final['fired'] > 1 and record['peakFragments']>0
    elif name == 'z-laser':
        checks['meltOverTime'] = record['firstCutS']>.05 and final['opened']>0 and record['peakFragments']==0
    failures.extend(name+' '+key for key,value in checks.items() if not value)
    metrics[name]=summary
if not cases: failures.append('No matching case')
base.with_suffix('.metrics.json').write_text(json.dumps({'cases':metrics,'failures':failures},indent=2))
print('Checks:',failures or 'PASS')
if failures: sys.exit(1)
