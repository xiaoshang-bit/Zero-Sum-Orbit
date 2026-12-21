"""From the project root with existing core .obj files: python -B tests/dev120/run.py [debug|release]."""
import itertools
import json
import math
import os
from pathlib import Path
import shutil
import subprocess
import sys

sys.dont_write_bytecode=True
sys.path.insert(0,"tools")
from build import vc_environment

mode=sys.argv[1] if len(sys.argv)>1 else "debug"
if mode not in ("debug","release") or not __debug__:
    raise SystemExit("Use Python with assertions enabled and debug or release core objects.")
out=Path("build/laser_dev120/regression")/mode
env=vc_environment()
for key in ("APPDATA","LOCALAPPDATA","TEMP","TMP"):
    d=out/key
    d.mkdir(exist_ok=True,parents=True)
    env[key]=str(d.resolve())
objects=sorted(Path("src/core").glob(f"*.windows.template_{mode}.x86_64.obj"))
assert any(p.name.startswith("systems.") for p in objects), "Missing existing core objects"
exe=out/"laser.exe"
command=["/nologo","/std:c++17","/EHsc","/MT","/utf-8","/DNOMINMAX","/Ithird_party","/Isrc",
         "tests/dev120/laser.cpp","/Fo"+str(out/"laser.obj"),"/Fe"+str(exe),
         "/link","/OPT:REF","/INCREMENTAL:NO",*(["/LTCG"] if mode=="release" else []),*map(str,objects),
         "user32.lib","shell32.lib","advapi32.lib","winmm.lib","bcrypt.lib"]
rsp=out/"laser.rsp"
rsp.write_text(" ".join(command))
subprocess.run([shutil.which("cl.exe",path=env["PATH"]),"@"+str(rsp)],env=env,check=True,timeout=180)
result=out/"results.json"
subprocess.run([str(exe),str(result)],env=env,check=True,timeout=90)
data=json.loads(result.read_text(encoding="utf8"))

# Every transition must occur in order, irrespective of small timing differences.
core,frame,second="p-lab-core","p-lab","p-second"
near_far=[(core,0),(core,1)]
armored=[(frame,0),*near_far,(frame,2)]
expected={
    "bare":near_far, "off_axis":near_far, "plate":[*near_far,(frame,2)],
    "armored":armored, "oblique":armored, "tandem":[*near_far,(second,2),(second,3)],
}
assert set(data)==set(expected)|{"miss","finite","finite_rear"}
for name,test in data.items():
    rows=test["rows"][1:]
    end=rows[-1]
    assert test["timelineChecked"]>=10,name
    assert all(0<=r["absorbed"]<=r["optical"]+1e-6 for r in rows),name
    assert all(r["absorbed"]>=p["absorbed"] for p,r in zip(rows,rows[1:])),name
    assert all(r["through"]==("已贯穿" in r["status"]) for r in rows),name
    if name=="miss":
        assert all(r["walls"]==r["power"]==r["absorbed"]==0 and not r["part"]
                   and not r["through"] and r["active"] and r["optical"]>0 for r in rows),name
    elif name in ("finite","finite_rear"):
        # Both limits fall partway through a 50 ms tick. Debit only the live fraction.
        limit=.475 if name=="finite" else .775
        assert math.isclose(end["exposure"],limit) and math.isclose(end["optical"],750000*limit),name
        assert math.isclose(end["absorbed"],450000*limit) and all(not r["through"] for r in rows),name
        assert all(r["active"]==(r["t"]<limit) for r in rows),name
        stopped=[r for r in rows if not r["active"]]
        assert all(not r["part"] and r["power"]==0 and r["absorbed"]==end["absorbed"] for r in stopped),name
        assert stopped[0]["walls"]==(1 if name=="finite_rear" else 0),name
    else:
        stages=[k for k,_ in itertools.groupby((r["part"],r["walls"]) for r in rows)]
        count=4 if name=="tandem" else 2
        assert stages==[*expected[name],("",count)],(name,stages)
        assert all(r["active"] and (bool(r["part"])==(r["power"]>0)==(not r["through"])) for r in rows),name
        escaped=[r for r in rows if r["through"]]
        assert len(escaped)>3 and escaped[0]["optical"]<end["optical"],name
        assert all(r["absorbed"]==end["absorbed"]>0 for r in escaped),name
        assert all(before["absorbed"]==after["absorbed"] for before,after in zip(rows,rows[1:])
                   if after["through"]),name
        assert [e["type"] for e in test["events"]].count("laser-through")==1,name
        parts={p["id"]:p for p in test["parts"]}
        if frame in parts:
            gaps=parts[frame]["cppFrameOpenings"]
            assert any(g["y"]<0 and g["frameLost"] for g in gaps),name
            if name!="plate":
                assert any(g["y"]>0 and g["layersLost"]==1 for g in gaps),name
        # On the offset ray both holes must lie on the actual incident line.
        # Allow 1 mm for precision loss at the lab's very large world coordinates.
        angle=math.radians(test["angle"])
        for part in ([core,second] if count==4 else [core]):
            holes=[p for p in parts[part]["cppImpactSites"] if p.get("tankMelt") and p["penetrated"]]
            assert len(holes)==2 and holes[0]["y"]>0>holes[1]["y"],(name,part)
            for p in holes:
                error=p["x"]*math.cos(angle)+p["y"]*math.sin(angle)+test["offset"]
                assert abs(error)<.001,(name,part,error)
    print(f"{name:<10} absorbed {end['absorbed']:.1f} J, passed {end['walls']} walls, "
          f"checked {test['timelineChecked']} replay samples")
print(f"PASS {len(data)} laser regression cases. Details in {result}")
