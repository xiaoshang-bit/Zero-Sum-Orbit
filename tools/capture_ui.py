"""Capture bounded visible native UI frames of the new native UI for local review.

Capture uses the game explicit development flag and isolated user data.
This is a screenshot check, not a performance or system-stability benchmark.
"""
from __future__ import annotations

import argparse
import ctypes
from ctypes import wintypes
import datetime
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import time


ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from engine_log import classify_engine_log
from benchmark import set_client_size
from project_layout import allowed_candidate_executable,artifact_path

OUTPUT = ROOT / "build/ui_restore2"
PAGES = ("menu", "start", "assembly", "blueprints", "settings", "flight", "designer")
TIME_LIMIT = 20.0
PRIVATE_LIMIT = 1_200_000_000
LOG_LIMIT = 8 * 1024 * 1024


class ProcessMemory(ctypes.Structure):
    _fields_ = [("cb", wintypes.DWORD), ("PageFaultCount", wintypes.DWORD)] + [
        (name, ctypes.c_size_t) for name in (
            "PeakWorkingSetSize", "WorkingSetSize", "QuotaPeakPagedPoolUsage",
            "QuotaPagedPoolUsage", "QuotaPeakNonPagedPoolUsage",
            "QuotaNonPagedPoolUsage", "PagefileUsage", "PeakPagefileUsage", "PrivateUsage",
        )
    ]


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def png_size(path: Path) -> tuple[int, int]:
    with path.open("rb") as stream:
        header = stream.read(24)
    if len(header) != 24 or header[:8] != b"\x89PNG\r\n\x1a\n" or header[12:16] != b"IHDR":
        raise ValueError("The screenshot does not have a valid PNG header.")
    return struct.unpack(">II", header[16:24])


def capture(page: str, args, stamp: str, query_memory) -> dict:
    label = f"native_{args.label or page}_{args.resolution}"
    expected = OUTPUT / f"{label}.png"
    stdout_path = OUTPUT / f"{label}_{stamp}.log"
    engine_path = OUTPUT / f"{label}_{stamp}_engine.log"
    profile = OUTPUT / "native_profiles" / stamp / f"{page}_{args.resolution}"
    appdata, localdata = profile / "appdata", profile / "localdata"
    (appdata / "MoonFlightCPP").mkdir(parents=True)
    localdata.mkdir(parents=True)
    if args.shader_cache_seed:
        import shutil
        seed=Path(args.shader_cache_seed).resolve()
        if not seed.is_dir() or seed.name!="shader_cache":raise ValueError("Shader cache seed must name an existing shader_cache directory")
        shutil.copytree(seed,appdata/"MoonFlightCPP/shader_cache",dirs_exist_ok=True)
    (appdata / "MoonFlightCPP/settings.json").write_text(
        json.dumps({"language": "zh-CN", **args.preferences, "maxFPS": 60}), encoding="utf-8")
    environment = os.environ.copy()
    environment.update(APPDATA=str(appdata), LOCALAPPDATA=str(localdata))
    command = [str(args.runtime)]
    if args.executable is None:
        command.extend(["--path", str(ROOT / "godot")])
    command.extend([
        "--resolution", args.resolution, "--log-file", str(engine_path),
        "--quit-after", "3600",
        "--", "--page", page, "--frame-limit", "60", "--capture-ui", str(expected),
    ])
    for action in args.actions.split(","):
        if action:command.extend(["--action",action])
    old_capture=(expected.stat().st_mtime_ns,expected.stat().st_size) if expected.is_file() else None
    failures, samples = [], []
    process, reason, exit_code = None, None, None
    started = time.monotonic()
    window_resized=False
    try:
        with stdout_path.open("wb") as output:
            process = subprocess.Popen(
                command, cwd=args.runtime.parent if args.executable else ROOT / "godot",
                env=environment, stdout=output, stderr=subprocess.STDOUT,
                creationflags=subprocess.CREATE_NO_WINDOW,
            )
            while process.poll() is None:
                elapsed = time.monotonic() - started
                if not window_resized:window_resized=set_client_size(process.pid,*args.dimensions)
                memory = ProcessMemory()
                memory.cb = ctypes.sizeof(memory)
                okay = query_memory(wintypes.HANDLE(int(process._handle)), ctypes.byref(memory), memory.cb)
                if okay:
                    samples.append({
                        "seconds": round(elapsed, 4), "privateBytes": memory.PrivateUsage,
                        "workingSetBytes": memory.WorkingSetSize,
                        "peakPrivateBytes": memory.PeakPagefileUsage,
                        "peakWorkingSetBytes": memory.PeakWorkingSetSize,
                    })
                    if max(memory.PrivateUsage, memory.PeakPagefileUsage) > PRIVATE_LIMIT:
                        reason = "private_memory_limit"
                elif process.poll() is None:
                    reason = "memory_query_failed"
                if sum(path.stat().st_size for path in (stdout_path, engine_path) if path.is_file()) > LOG_LIMIT:
                    reason = "log_size_limit"
                if elapsed >= TIME_LIMIT:
                    reason = "wall_clock_timeout"
                if reason:
                    # This handle belongs only to this script's created game.
                    process.kill()
                    process.wait(timeout=3)
                    break
                time.sleep(0.1)
            exit_code = process.wait(timeout=3)
    except Exception as error:
        failures.append(f"runner_exception: {type(error).__name__}: {error}")
    finally:
        if process is not None:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=3)
            exit_code = process.returncode

    with stdout_path.open("rb") as stream:
        stdout = stream.read(LOG_LIMIT).decode("utf-8", errors="replace")
    classified = classify_engine_log(stdout)
    errors = classified["engineErrors"]
    if reason:
        failures.append(reason)
    if exit_code != 0:
        failures.append(f"child_exit_code: {exit_code}")
    if errors:
        failures.append("engine_reported_errors")
    if not samples:
        failures.append("no_memory_samples")
    produced=[]
    if expected.is_file() and old_capture!=(expected.stat().st_mtime_ns,expected.stat().st_size):produced=[expected]
    final_frame=produced[0] if produced else None;dimensions=None
    if final_frame is None:failures.append("no_new_ui_capture")
    else:
        try:
            dimensions=png_size(final_frame)
            if dimensions!=args.dimensions:failures.append(f"unexpected_png_dimensions: {dimensions}")
        except (OSError,ValueError) as error:failures.append(f"screenshot_error: {error}")
    markers=[line for line in stdout.splitlines() if line.startswith("MOONFLIGHT_UI_CAPTURE ")]
    capture_info=None
    if len(markers)!=1:failures.append("missing_unique_capture_marker")
    else:
        try:
            capture_info=json.loads(markers[0].split(" ",1)[1])
            if (capture_info.get("width"),capture_info.get("height"))!=args.dimensions:failures.append("marker_dimensions_mismatch")
        except ValueError:failures.append("invalid_capture_marker")
    result = {
        "page": page, "captureInfo":capture_info, "passed": not failures, "failures": failures,
        "platformDiagnostics": classified["platformDiagnostics"],
        "passedWithPlatformDiagnostics": not failures and bool(classified["platformDiagnostics"]),
        "requestedResolution": args.resolution, "pngDimensions": dimensions,
        "visibleScreenshotCapture": True, "performanceBenchmark": False,
        "command": command, "processId": process.pid if process is not None else None,
        "exitCode": exit_code, "watchdogReason": reason,
        "wallSeconds": round(time.monotonic() - started, 4),
        "isolatedAPPDATA": str(appdata), "stdoutLog": str(stdout_path), "engineLog": str(engine_path),
        "engineErrors": errors[:25], "newFrames": [str(path) for path in produced],
        "actualFinalFrame": str(final_frame) if final_frame is not None else None,
        "screenshot": str(expected) if not failures else None,
        "screenshotSHA256": sha256(expected) if not failures else None,
        "processPrivateBytesPeak": max((sample["peakPrivateBytes"] for sample in samples), default=None),
        "processWorkingSetBytesPeak": max((sample["peakWorkingSetBytes"] for sample in samples), default=None),
        "memorySamples": samples,
    }
    (OUTPUT / f"{label}_{stamp}.json").write_text(
        json.dumps(result, ensure_ascii=False, indent=2), encoding="utf-8")
    return result


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--page", "--pages", dest="pages", default=",".join(PAGES))
    parser.add_argument("--resolution", default="1600x900")
    parser.add_argument("--actions",default="",help="Comma separated native actions before capture")
    parser.add_argument("--preferences",default="{}",help="JSON preferences for an isolated capture profile")
    parser.add_argument("--label",default="",help="Distinct artifact label for tabs and drawers")
    parser.add_argument("--executable", default="", help="Optional new project/dist/.../零和轨道.exe or configured runtime; old default exports are refused.")
    parser.add_argument("--timeout",type=float,default=TIME_LIMIT,help="Bounded per-page wait, 1..60 seconds (default20)")
    parser.add_argument("--shader-cache-seed",default="",help="Reuse only an existing shader_cache directory in otherwise isolated profiles")
    args = parser.parse_args()
    if not 1<=args.timeout<=60:parser.error("--timeout must be between1 and60seconds")
    globals()["TIME_LIMIT"]=args.timeout
    if args.label and not re.fullmatch(r"[A-Za-z0-9_]{1,40}",args.label):parser.error("Invalid capture label")
    try:args.preferences=json.loads(args.preferences)
    except ValueError:parser.error("--preferences must be valid JSON")
    if not isinstance(args.preferences,dict):parser.error("--preferences must be an object")
    if os.name != "nt":
        parser.error("Windows ctypes process counters are required.")
    pages = [page.strip() for page in args.pages.split(",") if page.strip()]
    if not pages or len(pages) != len(set(pages)) or any(page not in PAGES for page in pages):
        parser.error("Choose distinct pages from: " + ",".join(PAGES))
    if args.label and len(pages)!=1:parser.error("--label requires exactly one page")
    size = re.fullmatch(r"([0-9]+)x([0-9]+)", args.resolution)
    if size is None:
        parser.error("--resolution must be WIDTHxHEIGHT.")
    args.dimensions = tuple(map(int, size.groups()))
    if not 960 <= args.dimensions[0] <= 4096 or not 540 <= args.dimensions[1] <= 2160:
        parser.error("Resolution must be between 960x540 and 4096x2160.")
    args.executable = (ROOT / args.executable).resolve() if args.executable else None
    if args.executable is not None:
        if not allowed_candidate_executable(ROOT,args.executable):
            parser.error("--executable must name a new project/dist subdirectory/零和轨道.exe or exactly the configured runtime; old exports are refused.")
        artifacts = [args.executable, args.executable.parent / "MoonFlightProbe.exe",
                     *sorted(args.executable.parent.glob("*.dll"))]
        args.runtime = args.executable
    else:
        args.runtime = ROOT / "tools/runtime/Godot.exe"
        artifacts = [args.runtime, ROOT / "godot/bin/moonflight.windows.template_debug.x86_64.dll",
                     ROOT / "godot/bin/MoonFlightProbe.exe"]
    if any(not path.is_file() for path in artifacts):
        parser.error("The new runtime, native DLL and automatic probe must be built before capture.")
    OUTPUT.mkdir(parents=True, exist_ok=True)
    stamp = datetime.datetime.now(datetime.timezone.utc).strftime("%Y%m%dT%H%M%S%fZ")
    query = ctypes.WinDLL("psapi", use_last_error=True).GetProcessMemoryInfo
    query.argtypes = [wintypes.HANDLE, ctypes.POINTER(ProcessMemory), wintypes.DWORD]
    query.restype = wintypes.BOOL
    report = {
        "startedUTC": stamp, "scope": "bounded visible native screenshots; no performance claim",
        "limits": {"secondsPerPage": TIME_LIMIT, "privateBytes": PRIVATE_LIMIT, "logBytes": LOG_LIMIT,
                   "captureAfterFrames": 24, "sampleSeconds": 0.1},
        "binarySHA256": {artifact_path(ROOT,path): sha256(path) for path in artifacts},
        "requestedPages": pages, "results": [], "passed": False,
        "platformDiagnostics": [], "passedWithPlatformDiagnostics": False,
    }
    report_path = OUTPUT / f"native_capture_results_{stamp}.json"
    for page in pages:
        result = capture(page, args, stamp, query)
        report["results"].append(result)
        report["platformDiagnostics"].extend({"page": page, **item} for item in result["platformDiagnostics"])
        report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
        print(json.dumps({key: result[key] for key in ("page", "passed", "failures", "exitCode", "actualFinalFrame", "screenshot")}, ensure_ascii=False), flush=True)
        if not result["passed"]:
            break
    report["passed"] = len(report["results"]) == len(pages) and all(result["passed"] for result in report["results"])
    report["passedWithPlatformDiagnostics"] = report["passed"] and bool(report["platformDiagnostics"])
    report_path.write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding="utf-8")
    print(f"Report: {report_path}", flush=True)
    raise SystemExit(0 if report["passed"] else 1)


if __name__ == "__main__":
    main()
