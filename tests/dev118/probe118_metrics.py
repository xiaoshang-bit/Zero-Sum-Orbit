"""Compare material continuity, frame origins, fragment births, and visual work per laboratory hit."""
from pathlib import Path
import math,sys,json,cmath
base=Path(sys.argv[1])
doc=json.loads(base.read_bytes())
def z(p):return complex(p['x'],p['y'])
def pos(p):return complex(p['x']*1000,(p['y']-1.e9)*1000)
def vel(p):return complex(p['vx'],p['vy'])*1000
def xy(u):return [u.real,u.imag]
def R(angle):return cmath.exp(1j*angle)
def at(p,q=0,dt=0):
    s=p["state"]
    arm=R(s["theta"]+dt*s["omega"])*(z(p)-z(p["com"])+R(p["angle"])*q)
    return pos(s)+vel(s)*dt+arm,vel(s)+1j*s['omega']*arm
def part(p):
    o,v=at(p)
    return dict(id=p["id"],originM=xy(o),originVelocityMS=xy(v),comM=xy(pos(p["state"])),velocityMS=xy(vel(p["state"])),omega=p["state"]["omega"],massKg=p["mass"],sites=len(p["sites"]),spans=len(p["active"]),cuts=p["cuts"])
def pairs(a,b):
    for beam,f,t in a['active']:
        for beam2,f2,t2 in b['active']:
            if beam2!=beam or max(f,f2)>=min(t,t2):continue
            m=doc['memberTable'][beam];start=complex(*m['a']);edge=complex(*m['b'])-start
            yield beam,start+edge*(max(f,f2)+min(t,t2))*.5
def inspect(name,case):
    ss=case['samples'];prev=ss[0];split=None;diagnostics=[];hits=[];flash=[];born=[];samples=0
    for i,s in enumerate(ss):
        if len(s['parts'])>1 and split is None:split=i
        t=s['t'];dt=t-prev['t']
        notes=dict(timeS=t,contacts=s['contacts'],parts=[part(p) for p in s['parts']],continuousPoints=0,
             maxPointResidualM=0,maxPointVelocityDeltaMS=0,maxOriginResidualM=0,originGapM=0,originVelocityGapMS=0,
             comSpeedDifferenceMS=0,spinCorrectedComVelocityGapMS=0,maxOmegaGap=0,debrisRecords=len(s['debris']),
             physicalFragments=sum(bool(d.get("cppFragment")) for d in s['debris']))
        for a in prev['parts']:
            for b in s['parts']:
                matched=list(pairs(a,b));notes["continuousPoints"]+=len(matched)
                if matched:notes['maxOriginResidualM']=max(notes['maxOriginResidualM'],abs(at(a,0,dt)[0]-at(b)[0]))
                for idx,q in matched:
                    pa,va=at(a,q,dt);pb,vb=at(b,q);samples+=1
                    if abs(pa-pb)>notes['maxPointResidualM']:
                        notes.update(maxPointResidualM=abs(pa-pb),worstSharedBeam=idx,expectedM=xy(pa),actualM=xy(pb))
                    notes['maxPointVelocityDeltaMS']=max(notes['maxPointVelocityDeltaMS'],abs(va-vb))
        a=s['parts'][0];o,v=at(a)
        for b in s['parts'][1:]:
            u,w=at(b);dv=vel(a['state'])-vel(b['state']);dr=pos(a['state'])-pos(b['state'])
            notes['originGapM']=max(notes['originGapM'],abs(o-u));notes['originVelocityGapMS']=max(notes['originVelocityGapMS'],abs(v-w))
            notes['comSpeedDifferenceMS']=max(notes['comSpeedDifferenceMS'],abs(dv))
            notes['spinCorrectedComVelocityGapMS']=max(notes['spinCorrectedComVelocityGapMS'],abs(dv-1j*a['state']['omega']*dr))
            notes['maxOmegaGap']=max(notes['maxOmegaGap'],abs(a['state']['omega']-b['state']['omega']))
        for e in s['events']:
            if e.get('type')=='part-breakup':
                flash.append(dict(t=t,id=e['partId'],radiusM=e.get('radiusM',0),energyJ=e.get('energyJ',0),positionM=xy(pos(e['position']))))
            if e.get('kind')=='impact' and 'depositedEnergyJ' in e:
                hit={k:e[k] for k in ('time','partId','depositedEnergyJ','energyJ','residualJ','penetrated')}
                sites=[q for p in s['parts'] for q in p['sites'] if abs(q['timeS']-e['time'])<1.e-8]
                if sites:hit['site']=sites[0]
                hits.append(hit)
        for d in s['debris']:
            if not d.get('cppFragment') or abs(d['bornTimeS']-t)>1.e-8:continue
            local=complex(d.get('fragmentOriginX',0),d.get('fragmentOriginY',0))
            expected,v_expected=at(prev['parts'][0],local,dt);f=d['s']
            born.append(dict(id=d['id'],t=t,massKg=d.get('fragmentMassKg'),radiusM=d.get('fragmentRadiusM'),positionM=xy(pos(f)),birthPositionResidualM=abs(expected-pos(f)),birthVelocityDeltaMS=abs(v_expected-vel(f))))
        diagnostics.append(notes);prev=s
    post=diagnostics[split:] if split else []
    peak=lambda seq,k:max((item[k] for item in seq),default=0)
    dep=sum(h['depositedEnergyJ'] for h in hits)
    ej=sum(h.get('site',{}).get('visualEjectaEnergyJ',0) for h in hits)
    summary=dict(firstSplitS=ss[split]['t'] if split else None,states=len(ss),sharedPoints=samples,contacts=ss[-1]['contacts'],
        worstPositionResidualM=peak(diagnostics,'maxPointResidualM'),maxOriginResidualM=peak(diagnostics,'maxOriginResidualM'),
        maxOriginGapM=peak(post,'originGapM'),maxOriginVelocityGapMS=peak(post,'originVelocityGapMS'),maxComSpeedDifferenceMS=peak(post,'comSpeedDifferenceMS'),
        maxSpinCorrectedGapMS=peak(post,'spinCorrectedComVelocityGapMS'),maxOmegaGap=peak(post,'maxOmegaGap'),
        peakDebrisRecords=peak(diagnostics,'debrisRecords'),fragmentBirths=len(born),worstFragmentBirthResidualM=peak(born,'birthPositionResidualM'),
        fullPartBreakups=len(flash),fullPartBurstEnergyJ=sum(f['energyJ'] for f in flash),
        impactDepositedJ=dep,visualEjectaBudgetJ=ej,visualEjectaToDepositedRatio=ej/dep if dep else None)
    print(name,json.dumps(summary))
    keyframes=sorted({0,20,27,28,29,30,42,62,142,len(ss)-1}|({split-1,split,split+1} if split else set()))
    return dict(summary=summary,impacts=hits,flashes=flash,fragmentBirths=born,keyframes=[diagnostics[k] for k in keyframes if k<len(ss)],frames=diagnostics)
reports={name:inspect(name,case) for name,case in doc["cases"].items()}
failures=[]
for name,report in reports.items():
    s=report['summary']
    if (s['firstSplitS'] is None)!=(name=='low'):failures.append(name+" unexpected split result")
    if s["worstPositionResidualM"]>.001:failures.append(name+" instant material jump")
    if s['maxOriginGapM']>.025:failures.append(name+" long-term material drift")
    if s["maxOriginVelocityGapMS"]>.001:failures.append(name+" split velocity kick")
    if s["maxOmegaGap"]>1.e-5:failures.append(name+" angular discontinuity")
    if s['fullPartBreakups']:failures.append(name+" full truss flashes")
    if s['worstFragmentBirthResidualM']>.001:failures.append(name+" fragment birth offset")
reports["failures"]=failures
base.with_suffix('.metrics.json').write_text(json.dumps(reports,indent=2,ensure_ascii=False),encoding="utf8")
print("Checks:",failures or "PASS")
if failures and '--require-fix' in sys.argv:sys.exit(1)
