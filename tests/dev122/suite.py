"""CIWS headless replay and live-report correctness checks.
From project root after building the normal C++ game objects:
  .venv/Scripts/python.exe -B tests/dev122/run.py build current debug
  .venv/Scripts/python.exe -B tests/dev122/suite.py current
  .venv/Scripts/python.exe -B tests/dev122/suite.py current --verify
The optional --ship flag also exercises a local ship.json in build/armor_dev122/bench.
No player files are required for the two default scenarios.
"""
import argparse
import json
import math
from pathlib import Path
import re
import subprocess
import sys

args=argparse.ArgumentParser(description=__doc__)
args.add_argument("label")
args.add_argument("--ship",action="store_true")
args.add_argument("--verify",action="store_true",help="For post-fix binaries only. Compare three live snapshots to a fresh report at every tick.")
args.add_argument("--compare",metavar="LABEL",help="Require sampled contact counts and structural states to match another run.")
args.add_argument("--repeat",type=int,default=1,help="Repeat a timed run, selecting the median total time.")
options=args.parse_args()
if not __debug__ or options.repeat<1 or options.repeat>9:
    raise SystemExit("Use Python assertions and one to nine repetitions")
for label in (options.label,options.compare):
    if label is not None and not re.fullmatch("[a-zA-Z0-9_-]+",label):
        raise SystemExit("Bad build label")
work=Path("build/armor_dev122/bench")
out=work/options.label
specs={
    "plate":"plate p-frame ciws-1130 ap 3 .2 0 0 1",
    "long":"long p-frame ciws-1130 ap 3 .9 0 0 1",
}
if options.ship:
    if not (work/"ship.json").is_file():
        raise SystemExit("No optional local ship.json fixture")
    specs.update({
        "defaultship":"ship p25 ciws-1130 ap 2 .03 0 0 .8",
        "reactor":"ship p25 ciws-1130 ap 3 .2 3 0 1"
    })
def rows(path):
    return [json.loads(row) for row in path.read_text(encoding="utf8").splitlines()]
def stable(row):
    return {k:v for k,v in row.items() if k not in ("ms","copyMs","simMs","reportMs","verified")}
def report_stats(samples):
    seq=sorted(samples)
    return dict(totalMs=round(sum(seq),3),meanMs=round(sum(seq)/len(seq),3),
                p95Ms=round(seq[math.ceil(.95*len(seq))-1],3),maxMs=round(seq[-1],3))

summary={"build":options.label,"verify":options.verify,"compare":options.compare,
         "sampleIntervalS":.05,"repeat":options.repeat,
         "scope":"LaboratorySession CPU only, no graphics. Report time includes swapping the previous screen snapshot. Verification and postprocessing excluded.",
         "cases":{}}
for name,spec in specs.items():
    runs=[]
    current=name+("_verify" if options.verify else "")
    for repeat in range(options.repeat):
        suffix=current if repeat==0 else current+str(repeat)
        cmd=[sys.executable,"-B","tests/dev122/run.py","run",options.label,suffix,*spec.split()]
        if options.verify:cmd.append("verify")
        subprocess.run(cmd,check=True,stdout=subprocess.DEVNULL)
        data=rows(out/(suffix+".jsonl"))
        first,last=data[0],data[-1]
        assert last["contacts"]>0 and last["perforations"]>0, name
        assert last["fired"]==last["scheduled"]>1, name
        assert last["openings"]>=2 and 0<last["projected"]<first["projected"], name
        assert all(r["area"]>0 and r["panels"]>0 and r["frames"]>r["detached"] for r in data),name
        assert all(a["projected"]+.000001>=b["projected"] for a,b in zip(data,data[1:])),name
        assert all(r["verified"]==options.verify for r in data)
        if options.compare:
            ref=rows(work/options.compare/(name+".jsonl"))
            assert len(data)==len(ref),(name,len(data),len(ref))
            for a,b in zip(data,ref):
                assert stable(a)==stable(b),(name,a["t"],[k for k,v in stable(a).items() if v!=b.get(k)])
        simulation=report_stats([s["ms"] for s in data[1:]])
        reports=report_stats([s["copyMs"] for s in data])
        runs.append({"samples":len(data),"liveComparisons":3*len(data) if options.verify else 0,
                     "simulation":simulation,"reports":reports,
                     "finish":{k:last[k] for k in ("t","steps","fired","contacts","perforations","openings","frames","parts","wounds","debris","area","projected")},
                     "initialProjectionM2":first["projected"],"peakDebris":max(r["debris"] for r in data),
                     "peakRounds":max(r["active"] for r in data)})
    median=sorted(runs,key=lambda r:r["simulation"]["totalMs"]+r["reports"]["totalMs"])[len(runs)//2]
    summary["cases"][name]={"median":median,"runs":runs,"parameters":spec}
    print(name,median["finish"]["openings"],"holes",median["simulation"]["totalMs"],"sim ms",
          median["reports"]["totalMs"],"report ms",median["liveComparisons"],"checks",flush=True)
summary["passed"]=True
target=out/("verification.json" if options.verify else "benchmark.json")
target.write_text(json.dumps(summary,ensure_ascii=False,indent=2)+"\n",encoding="utf8")
print("PASS",target)
