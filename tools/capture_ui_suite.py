"""Bounded screenshot matrix for native major windows, not an FPS benchmark."""
from pathlib import Path
import argparse, datetime, json, subprocess, sys

ROOT=Path(__file__).resolve().parents[1]

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--executable',required=True)
    args=parser.parse_args()
    cases=[]
    def add(page,action,label,size='1600x900',preferences=None):
        cases.append(dict(page=page,actions=action,label=label,resolution=size,preferences=preferences or {}))
    for tab in ['basic','game','language','graphics']:
        add('settings','settings_tab:'+tab,'settings_'+tab)
    add('designer','','designer_gate')
    for tab in ['geometry','nodes','animation','properties','export']:
        action='designer/gate_type:engine,designer/gate_create' if tab=='geometry' else 'fixture:rcs-plume' if tab=='animation' else 'fixture:rcs-nodes,designer/tab:'+tab
        add('designer',action,'designer_'+tab)
    add('flight','fixture:flight-ui','flight_main','2544x1318')
    for drawer in ['parts','thermal','navigation','sensor_window']:
        add('flight','fixture:flight-ui,flight_'+drawer,'flight_'+drawer)
    # Native action "plan" opens the navigation panel.
    for item in cases:
        if item['label']=='flight_navigation':item['actions']='fixture:flight-ui,plan'
        if item['label']=='flight_parts':item['actions']='fixture:flight-ui,parts'
    for size in ['960x540','1920x1080','2560x1440','3840x2160']:
        add('settings','settings_tab:graphics','settings_graphics',size)
        add('flight','fixture:flight-ui','flight_main',size)
        add('designer','designer/gate_type:engine,designer/gate_create','designer_geometry',size)
    add('settings','settings_tab:graphics','settings_graphics','2542x1319')
    add('designer','designer/gate_type:engine,designer/gate_create','designer_geometry','2557x1324')
    for scale in [.75,1.25]:
        add('flight','fixture:flight-ui','flight_sample_'+str(scale).replace('.','_'),preferences={'renderScale':scale,'showPerformance':True})
    stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
    report={'utc':stamp,'scope':'finite-frame screenshots, actual dimensions and engine errors; manual visual review separate','cases':[],'passed':False}
    output=ROOT/'build/ui_restore2'/('suite_'+stamp+'.json')
    output.parent.mkdir(parents=True,exist_ok=True)
    for case in cases:
        command=[sys.executable,'tools/capture_ui.py','--executable',args.executable,'--page',case['page'],'--actions',case['actions'],'--label',case['label'],'--resolution',case['resolution'],'--preferences',json.dumps(case['preferences'])]
        process=subprocess.run(command,cwd=ROOT,stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding='utf-8',errors='replace')
        print(process.stdout,flush=True)
        references=[line.removeprefix('Report: ') for line in process.stdout.splitlines() if line.startswith('Report: ')]
        case.update(exitCode=process.returncode,report=references[-1] if references else None)
        if process.returncode==0 and references:
            captured=json.loads(Path(references[-1]).read_text(encoding='utf-8'))['results'][0]['captureInfo']
            if captured['page']!=case['page']:case['exitCode']=1;case['failure']='wrong_page'
            scale=case['preferences'].get('renderScale',1)
            if scale!=1:
                width,height=map(int,case['resolution'].split('x'))
                expected={'width':round(width*scale),'height':round(height*scale)}
                if captured.get('worldRenderSize')!=expected:case['exitCode']=1;case['failure']='world_sampling_size_mismatch'
        report['cases'].append(case)
        report['passed']=len(report['cases'])==len(cases) and all(c['exitCode']==0 for c in report['cases'])
        output.write_text(json.dumps(report,ensure_ascii=False,indent=2),encoding='utf-8')
        if case['exitCode']:raise SystemExit(case['exitCode'])
    print('UI_SUITE_PASSED '+str(output),flush=True)

if __name__=='__main__':main()
