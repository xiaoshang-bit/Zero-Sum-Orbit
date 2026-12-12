"""Fetch only Windows x64 members from the official 1.28 GB template ZIP using HTTP ranges."""
from pathlib import Path
import hashlib, io, json, urllib.request, zipfile

ROOT=Path(__file__).resolve().parents[1]
URL='https://github.com/godotengine/godot-builds/releases/download/4.7.2-stable/Godot_v4.7.2-stable_export_templates.tpz'
SIZE=1281349702
class RemoteZip(io.RawIOBase):
    def __init__(self):self.position=0;self.cache={}
    def readable(self):return True
    def seekable(self):return True
    def tell(self):return self.position
    def seek(self,offset,whence=0):
        self.position=offset if whence==0 else self.position+offset if whence==1 else SIZE+offset
        return self.position
    def read(self,n=-1):
        n=SIZE-self.position if n<0 else min(n,SIZE-self.position)
        if n<=0:return b''
        start=self.position;key=(start,n)
        if key not in self.cache:
            req=urllib.request.Request(URL,headers={'Range':f'bytes={start}-{start+n-1}','User-Agent':'MoonFlight-Cpp-Build'})
            with urllib.request.urlopen(req,timeout=90) as response:
                if response.status!=206:raise RuntimeError('Official asset server did not support byte ranges')
                data=response.read()
            if len(data)!=n:raise RuntimeError('Incomplete template archive range')
            if n<1024*1024:self.cache[key]=data
        else:data=self.cache[key]
        self.position+=len(data);return data

def main():
    output=ROOT/'build/export_templates';output.mkdir(parents=True,exist_ok=True)
    manifest={}
    with zipfile.ZipFile(RemoteZip()) as archive:
        wanted=[i for i in archive.infolist() if i.filename.rsplit('/',1)[-1] in ('version.txt','windows_debug_x86_64.exe','windows_release_x86_64.exe','windows_debug_x86_64_console.exe','windows_release_x86_64_console.exe')]
        if len(wanted)<3:raise RuntimeError('Matching Windows template members not found')
        for member in wanted:
            name=member.filename.rsplit('/',1)[-1];path=output/name
            if not path.exists() or path.stat().st_size!=member.file_size:
                print('Downloading',name,'compressed_bytes',member.compress_size,flush=True)
                path.write_bytes(archive.read(member))
            manifest[name]={'bytes':path.stat().st_size,'sha256':hashlib.sha256(path.read_bytes()).hexdigest(),'zip_crc32':f'{member.CRC:08x}'}
            print('Verified',name,flush=True)
    (output/'manifest.json').write_text(json.dumps({'source':URL,'files':manifest},indent=2),encoding='utf-8')
if __name__=='__main__':main()
