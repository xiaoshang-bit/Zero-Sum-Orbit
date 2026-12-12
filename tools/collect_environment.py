"""Record the local Windows benchmark environment; no machine settings change."""
from pathlib import Path
import ctypes,datetime,json,os,platform,shutil,subprocess,winreg
from ctypes import wintypes

ROOT=Path(__file__).resolve().parents[1]
class MemoryStatus(ctypes.Structure):
    _fields_=[('length',wintypes.DWORD),('loadPercent',wintypes.DWORD)]+[(name,ctypes.c_ulonglong) for name in ['totalPhysicalBytes','availablePhysicalBytes','totalCommitBytes','availableCommitBytes','totalVirtualBytes','availableVirtualBytes','availableExtendedVirtualBytes']]

def main():
    (ROOT/'build').mkdir(parents=True,exist_ok=True)
    with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE,r'HARDWARE\DESCRIPTION\System\CentralProcessor\0') as key:cpu=winreg.QueryValueEx(key,'ProcessorNameString')[0].strip()
    memory=MemoryStatus();memory.length=ctypes.sizeof(memory)
    if not ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(memory)):raise ctypes.WinError()
    result={'recordedUTC':datetime.datetime.now(datetime.timezone.utc).isoformat(),'cpu':cpu,'logicalProcessors':os.cpu_count(),'os':platform.platform(),'memory':{name:getattr(memory,name) for name,_ in MemoryStatus._fields_ if name!='length'},'targetHardwareVerified':False,'target':{'cpu':'i5-13400F','ramBytes':8*1024**3,'gpu':'RTX 4060'},'notes':['Development-machine measurements do not establish target hardware performance.','Benchmark windows are resized to the requested client area even when larger than the desktop.','Working set/private commit are process values; GPU total memory includes other applications.']}
    executable=shutil.which('nvidia-smi')
    if executable:
        process=subprocess.run([executable,'--query-gpu=name,driver_version,memory.total,memory.used','--format=csv,noheader,nounits'],capture_output=True,text=True,timeout=15)
        result['gpuQuery']=process.stdout.strip();result['gpuQueryExitCode']=process.returncode
    destination=ROOT/'build/benchmark_environment.json';destination.write_text(json.dumps(result,ensure_ascii=False,indent=2),encoding='utf-8')
    print(json.dumps(result,ensure_ascii=False,indent=2))

if __name__=='__main__':main()
