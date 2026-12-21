"""Run from project root, after the corresponding tools/build.py --target template_release build.

.venv/Scripts/python.exe -B tests/dev119/bench/bench.py build dev119
.venv/Scripts/python.exe -B tests/dev119/bench/bench.py suite dev119 3
.venv/Scripts/python.exe -B tests/dev119/bench/bench.py run dev119 bronto 50

For a baseline, compile the same driver in the dev118 source tree with its own
Release objects. Use --frozen with a copy of the dev118 src/core headers and
Release objects in build/modules_dev119/bench/old/src/core if available.
The timing includes laboratory advancement and report production only.
"""
from pathlib import Path
import hashlib
import json
import math
import os
import re
import shutil
import statistics
import subprocess
import sys

sys.dont_write_bytecode = True
sys.path.insert(0, "tools")
from build import vc_environment

HERE = Path(__file__).resolve().parent
OUT = Path("build/modules_dev119/bench")
CASES = {
    "bronto": ("daedalus-bronto", 0.),
    "titan": ("daedalus-titan", -60.),
    "pinch": ("z-pinch", 0.),
    "mount": ("daedalus-bronto", -19.),
}
CATALOG = Path("godot/data/parts_52.json")
GUNS = Path("godot/data/weapons_sensors_ai.json")


def sha(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def build(base, src, dirs):
    env = {**vc_environment(), **dirs}
    objects = sorted((src / "core").glob("*.windows.template_release.x86_64.obj"))
    assert any(p.name.startswith("fusion_structure.") for p in objects), "Build Release first"
    def signature():
        return {p.name: sha(p) for p in objects}
    before = signature()
    command = [
        "/nologo", "/std:c++17", "/EHsc", "/MT", "/utf-8", "/O2", "/GL",
        "/Ob3", "/fp:precise", "/DNOMINMAX", "/DWIN32_LEAN_AND_MEAN",
        "/Ithird_party", "/I" + str(src),
        str(HERE.relative_to(Path.cwd()) / "damage_bench.cpp"),
        "/Fo" + str(base.with_suffix(".obj")), "/Fe" + str(base.with_suffix(".exe")),
        "/link", "/OPT:REF", "/LTCG", "/INCREMENTAL:NO", *map(str, objects),
        "user32.lib", "shell32.lib", "advapi32.lib", "winmm.lib", "bcrypt.lib",
    ]
    base.with_suffix(".rsp").write_text(" ".join(command))
    subprocess.run([shutil.which("cl.exe", path=env["PATH"]), "@" + str(base.with_suffix(".rsp"))],
                   env=env, check=True, timeout=160)
    assert signature() == before, "Release objects changed during link"
    metadata = {
        "releaseObjects": before, "exe": sha(base.with_suffix(".exe")),
        "catalog": sha(CATALOG), "weaponCatalog": sha(GUNS),
        "driver": sha(HERE / "damage_bench.cpp"),
    }
    base.with_suffix(".objects.json").write_text(json.dumps(metadata, indent=2))


def run(base, dirs, label, case, ticks, repeat):
    name, offset = CASES[case]
    assert 1 <= ticks <= 150
    key = OUT / f"{label}_{case}_{ticks}_{repeat}"
    meta = json.loads(base.with_suffix(".objects.json").read_text())
    assert meta["exe"] == sha(base.with_suffix(".exe"))
    assert meta["catalog"] == sha(CATALOG) and meta["weaponCatalog"] == sha(GUNS)
    assert meta["driver"] == sha(HERE / "damage_bench.cpp")
    cmd = [str(base.with_suffix(".exe")), str(key.with_suffix(".jsonl")),
           "engine-" + name, str(offset), ".3", str(ticks)]
    try:
        status = subprocess.run(cmd, env={**os.environ, **dirs}, stdout=subprocess.DEVNULL,
                                timeout=48).returncode
    except subprocess.TimeoutExpired:
        status = "timeout"
    assert status in ("timeout", 0, 3), status
    rows = [json.loads(line) for line in key.with_suffix(".jsonl").read_text().splitlines()]
    if not rows:
        raise RuntimeError(f"{case}: no completed steps")
    cost = [row["stepMs"] + row["reportMs"] for row in rows]
    peak_keys = ("bodies", "parts", "detached", "destroyed", "debris", "cells",
                 "vertices", "moduleSlots", "wearEntries", "slotsMissing", "openings")
    res = dict(case=case, engine=name, offsetM=offset, timeout=status != 0, ticks=ticks, count=len(rows),
               advanceMs=sum(row["stepMs"] for row in rows),
               reportMs=sum(row["reportMs"] for row in rows), totalMs=sum(cost), maxMs=max(cost),
               p95Ms=sorted(cost)[math.ceil(len(rows)*.95)-1],
               peak={k: max(row[k] for row in rows) for k in peak_keys}, last=rows[-1],
               exe=meta["exe"], catalog=meta["catalog"], weaponCatalog=meta["weaponCatalog"],
               driver=meta["driver"])
    key.with_suffix(".summary.json").write_text(json.dumps(res, indent=2))
    print(f"{case} {repeat}: {res['totalMs']:.1f} ms, {res['p95Ms']:.2f} ms P95, "
          f"{res['last']['contacts']} contacts, {res['peak']['debris']} debris", flush=True)
    return res


def suite(base, dirs, label, repeats):
    assert 1 <= repeats <= 7
    results = dict(label=label, repeats=repeats, shotDistanceM=200, fireSeconds=.3,
                   gun="ciws-1130", ammo="ap", face="top", angleDeg=0,
                   simulatedSeconds=.5, sampleSeconds=.01, cases={})
    for case in CASES:
        samples = [run(base, dirs, label, case, 50, i) for i in range(1, repeats+1)]
        for sample in samples:
            assert sample["count"] == 50 and not sample["timeout"], sample
            assert sample["last"]["fired"] == 39 and sample["last"]["contacts"] > 0
            assert sample["peak"]["destroyed"] == 0
            assert sample["peak"] == samples[0]["peak"], "Inconsistent damage state across repeats"
        results["cases"][case] = dict(
            median={k: statistics.median(s[k] for s in samples)
                    for k in ("totalMs", "advanceMs", "reportMs", "maxMs", "p95Ms")},
            peak=samples[0]["peak"], contacts=samples[0]["last"]["contacts"],
            fired=samples[0]["last"]["fired"], samples=samples)
        (OUT / f"{label}_suite.json").write_text(json.dumps(results, indent=2))


if __name__ == "__main__":
    _, action, label, *args = sys.argv
    assert __debug__ and re.fullmatch("[a-zA-Z0-9_-]+", label)
    OUT.mkdir(exist_ok=True, parents=True)
    base = OUT / ("bench_" + label)
    temp = (OUT / "temp" / label).resolve()
    paths = dict(TMP=temp, TEMP=temp, APPDATA=temp/"app", LOCALAPPDATA=temp/"local")
    for path in paths.values():
        path.mkdir(exist_ok=True, parents=True)
    env = {k: str(v) for k, v in paths.items()}
    if action == "build":
        build(base, OUT / "old/src" if "--frozen" in args else Path("src"), env)
    elif action == "run":
        run(base, env, label, args[0] if args else "bronto", int(args[1]) if len(args) > 1 else 50, 0)
    elif action == "suite":
        suite(base, env, label, int(args[0]) if args else 3)
    else:
        raise SystemExit(__doc__)
