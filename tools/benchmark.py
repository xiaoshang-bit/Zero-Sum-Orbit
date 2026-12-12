"""Measure exported native builds. Results describe this machine, not an inferred target GPU."""
from pathlib import Path
import argparse,ctypes,hashlib,json,os,subprocess,time,datetime
from ctypes import wintypes
ROOT=Path(__file__).resolve().parents[1]
class ProcessMemory(ctypes.Structure):
    _fields_=[('cb',wintypes.DWORD),('PageFaultCount',wintypes.DWORD)]+[(name,ctypes.c_size_t) for name in ['PeakWorkingSetSize','WorkingSetSize','QuotaPeakPagedPoolUsage','QuotaPagedPoolUsage','QuotaPeakNonPagedPoolUsage','QuotaNonPagedPoolUsage','PagefileUsage','PeakPagefileUsage','PrivateUsage']]

def set_client_size(pid,width,height):
    """Resize only this benchmark's window, including when larger than the desktop."""
    user=ctypes.windll.user32
    callback_type=ctypes.WINFUNCTYPE(wintypes.BOOL,wintypes.HWND,wintypes.LPARAM)
    found=[]
    @callback_type
    def visit(hwnd,_):
        owner=wintypes.DWORD()
        user.GetWindowThreadProcessId(hwnd,ctypes.byref(owner))
        if owner.value==pid and user.IsWindowVisible(hwnd):found.append(hwnd)
        return True
    user.EnumWindows(visit,0)
    if not found:return False
    hwnd=found[0];outer=wintypes.RECT();client=wintypes.RECT()
    user.GetWindowRect(hwnd,ctypes.byref(outer));user.GetClientRect(hwnd,ctypes.byref(client))
    border_x=outer.right-outer.left-client.right
    border_y=outer.bottom-outer.top-client.bottom
    user.SetWindowPos.argtypes=[wintypes.HWND,wintypes.HWND,ctypes.c_int,ctypes.c_int,ctypes.c_int,ctypes.c_int,wintypes.UINT]
    if not user.SetWindowPos(hwnd,None,0,0,width+border_x,height+border_y,0x0014):raise ctypes.WinError()
    return True
def main():
    # This affects only the measuring process, never the user's Windows setting.
    if hasattr(ctypes.windll.user32,'SetProcessDpiAwarenessContext'):
        ctypes.windll.user32.SetProcessDpiAwarenessContext(ctypes.c_void_p(-4))
    parser=argparse.ArgumentParser()
    parser.add_argument('--seconds',type=float,default=120)
    parser.add_argument('--resolutions',default='1920x1080,2560x1440,3840x2160')
    parser.add_argument('--repeat',type=int,default=3)
    parser.add_argument('--page',default='flight')
    parser.add_argument('--actions',default='',help='Comma-separated native actions, e.g. engine or toggle_map')
    args=parser.parse_args()
    output_dir=ROOT/'build';output_dir.mkdir(parents=True,exist_ok=True)
    executable=ROOT/'零和轨道.exe'
    if not executable.is_file():executable=ROOT/'dist/windows/零和轨道.exe'
    if not executable.is_file():raise FileNotFoundError('Export the game or run this tool from the extracted Windows package')
    environment=os.environ.copy();environment['APPDATA']=str(ROOT/'build/userdata');environment['LOCALAPPDATA']=str(ROOT/'build/localdata')
    query=ctypes.windll.psapi.GetProcessMemoryInfo
    query.argtypes=[wintypes.HANDLE,ctypes.POINTER(ProcessMemory),wintypes.DWORD];query.restype=wintypes.BOOL
    results=[];stamp=datetime.datetime.now(datetime.timezone.utc).strftime('%Y%m%dT%H%M%SZ')
    binaries=[executable,*sorted(executable.parent.glob('*.dll'))]
    binary_hashes={p.name:hashlib.sha256(p.read_bytes()).hexdigest() for p in binaries}
    for resolution in args.resolutions.split(','):
        for iteration in range(args.repeat):
            name=f'benchmark_{stamp}_{args.page}_{resolution}_{iteration+1}'
            output=ROOT/'build'/f'{name}.log'
            cmd=[str(executable),'--resolution',resolution,'--disable-vsync','--log-file',str(ROOT/'build'/f'{name}_engine.log'),'--','--benchmark-seconds',str(args.seconds),'--page',args.page]
            for action in args.actions.split(','):
                if action:cmd+=['--action',action]
            samples=[];started=time.monotonic();size_forced=False
            with output.open('w',encoding='utf-8') as log:
                process=subprocess.Popen(cmd,cwd=executable.parent,env=environment,stdout=log,stderr=subprocess.STDOUT)
                while process.poll() is None:
                    if not size_forced and time.monotonic()-started>1.5:
                        size_forced=set_client_size(process.pid,*map(int,resolution.split('x')))
                    counters=ProcessMemory();counters.cb=ctypes.sizeof(counters)
                    if query(int(process._handle),ctypes.byref(counters),counters.cb):samples.append({'seconds':time.monotonic()-started,'privateBytes':counters.PrivateUsage,'workingSetBytes':counters.WorkingSetSize,'peakPrivateBytes':counters.PeakPagefileUsage,'peakWorkingSetBytes':counters.PeakWorkingSetSize,'pageFaults':counters.PageFaultCount})
                    if time.monotonic()-started>max(90,args.seconds*4+30):
                        process.terminate();raise RuntimeError('Benchmark did not finish: '+name)
                    time.sleep(.25)
            stdout=output.read_text(encoding='utf-8',errors='replace')
            payload=next((line.split('MOONFLIGHT_DIAGNOSTICS ',1)[1] for line in stdout.splitlines() if 'MOONFLIGHT_DIAGNOSTICS ' in line),None)
            if process.returncode or payload is None:raise RuntimeError('Benchmark failed, inspect '+str(output))
            result=json.loads(payload)
            fixtures=[a for a in args.actions.split(',') if a.startswith('fixture:')]
            if fixtures and result.get('fixture')!=fixtures[-1]:raise RuntimeError(f'Fixture was not applied: {fixtures[-1]}; see {output}')
            if result.get('page')!=args.page:raise RuntimeError(f'Wrong benchmark page: wanted {args.page}, actual {result.get("page")}; see {output}')
            wanted=list(map(int,resolution.split('x')));actual=result.get('windowSize',{})
            if [actual.get('width'),actual.get('height')]!=wanted:raise RuntimeError(f'Resolution mismatch: requested {wanted}, actual {actual}; see {output}')
            target=result.get('renderTargetSize',{})
            if [target.get('width'),target.get('height')]!=wanted:raise RuntimeError(f'Render target mismatch: requested {wanted}, actual {target}; see {output}')
            result.update({'requestedResolution':resolution,'resolutionVerified':True,'nativeRenderTargetVerified':True,'binarySHA256':binary_hashes,'actions':args.actions,'iteration':iteration+1,'exitCode':process.returncode,'wallSeconds':time.monotonic()-started,'renderer':next((line for line in stdout.splitlines() if 'Using Device:' in line),'unknown'),'memorySampleIntervalSeconds':.25,'processPrivateBytesPeak':max((s['peakPrivateBytes'] for s in samples),default=None),'processWorkingSetBytesPeak':max((s['peakWorkingSetBytes'] for s in samples),default=None),'memorySamples':samples})
            results.append(result)
            (ROOT/'build/benchmark_results.json').write_text(json.dumps(results,ensure_ascii=False,indent=2),encoding='utf-8')
            (ROOT/'build'/f'benchmark_results_{stamp}.json').write_text(json.dumps(results,ensure_ascii=False,indent=2),encoding='utf-8')
            print(json.dumps({k:v for k,v in result.items() if k!='memorySamples'},ensure_ascii=False),flush=True)
if __name__=='__main__':main()
