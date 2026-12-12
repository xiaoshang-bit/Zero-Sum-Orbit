"""Publish a verified Zero-Sum Orbit update. Credentials stay in the user's Git helper."""
from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import time
import zipfile

from project_layout import GAME_EXE, GAME_PCK, standalone_executable

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / "build/github"
REPO = "xiaoshang-bit/Zero-Sum-Orbit"
ORIGIN = f"https://github.com/{REPO}.git"
DLL = "moonflight.windows.template_release.x86_64.dll"
RUNTIME = (GAME_EXE, GAME_PCK, DLL, "bin/" + DLL, "MoonFlightProbe.exe")
SAFE_DOCS = ("D3D11启动.cmd",)
GIT = ["git", "-c", f"safe.directory={ROOT.as_posix()}",
       "-c", f"safe.directory={(ROOT/'third_party/godot-cpp').as_posix()}"]
GIT_ENV = dict(os.environ, GIT_TERMINAL_PROMPT="0", GCM_INTERACTIVE="Never")
PUBLIC = [".gitattributes", ".gitignore", ".gitmodules", "README.md", "SConstruct",
          "src", "tests", "godot", "tools", "docs/media", "docs/GITHUB.md",
          "build/extension_api.json", "build/gdextension_interface.json",
          "third_party/godot-cpp", "third_party/nlohmann", "third_party/clipper2",
          "third_party/polypartition", "third_party/scons-4.9.1-py3-none-any.whl"]


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def git(*args, capture=True):
    r = subprocess.run([*GIT, *args], cwd=ROOT, env=GIT_ENV, check=True,
                       stdout=subprocess.PIPE if capture else None)
    return r.stdout.decode("utf-8").strip() if capture else ""


def enabled():
    if not (ROOT / ".git").is_dir() or not shutil.which("git"):
        return False
    return subprocess.run([*GIT, "config", "--local", "--bool", "--get",
                           "zerosum.autosync"], cwd=ROOT, capture_output=True).stdout.strip() == b"true"


def sha(p):
    with p.open("rb") as fd:
        return hashlib.file_digest(fd, "sha256").hexdigest()


def read(p):
    return json.loads(p.read_text(encoding="utf-8-sig"))


def version():
    data = (ROOT / "godot/project.godot").read_text(encoding="utf-8")
    m = re.search(r'^config/version="([A-Za-z0-9._-]{1,80})"$', data, re.M)
    require(m and "dev" in m[1], "Missing development version")
    return m[1]


def verification_path():
    return ROOT / "dist" / ("PACKAGE_VERIFICATION_" + version().split("-CXX-")[-1] + ".json")


def archive_manifest(archive, expected):
    require(archive.resolve().parent == ROOT/"dist" and sha(archive) == expected, "Package hash mismatch")
    with zipfile.ZipFile(archive) as z:
        name, = [n for n in z.namelist() if n.endswith("/PACKAGE_MANIFEST.json")]
        return json.loads(z.read(name))["files"]


def make_player_zip():
    """Allowlist only verified player files, never include working profiles or diagnostics."""
    OUT.mkdir(parents=True, exist_ok=True)
    v = version()
    report = read(verification_path())
    require(report["passed"] and report["headlessValidation"] == "passed" and
            any(s.get("selfTestReportVerified") for s in report["steps"]), "Package has not passed verification")
    windows = report["packages"]["windows"]
    items = archive_manifest(ROOT/windows["path"], windows["sha256"])
    manifest = read(ROOT/"docs/build_manifest.json")["currentBuild"]
    require(manifest["version"] == v, "Outdated delivery manifest")
    candidate = (ROOT/manifest["candidateDirectory"]).resolve()
    require(candidate.parent == ROOT/"dist" and candidate.name.startswith("windows-"), "Unexpected candidate")
    body = standalone_executable(ROOT).parent
    files = list(RUNTIME) + [f for f in SAFE_DOCS if f in items]
    files += sorted(k for k in items if re.fullmatch(r"LICENSES/[\w.-]+\.(?:txt|json)", k))
    require(any(k.startswith("LICENSES/") for k in files), "Missing licenses")
    wanted = {}
    for f in files:
        path = candidate / f
        require(path.resolve() == path and sha(path) == items[f]["sha256"], "Candidate mismatch: " + f)
        wanted[f] = items[f]["sha256"]
        if f in RUNTIME:
            require(sha(body/f) == wanted[f] == manifest["binariesSHA256"][f], "Body mismatch: " + f)
    output = OUT / f"Zero-Sum-Orbit-{v}-Windows-x64.zip"
    meta = output.with_suffix(".json")
    if output.exists() and meta.exists():
        record = read(meta)
        if record["files"] == wanted and record["sha256"] == sha(output):
            return output, record
    temporary = output.with_suffix(".partial")
    with zipfile.ZipFile(temporary, "w", zipfile.ZIP_DEFLATED, compresslevel=1) as z:
        for f in files:
            entry = zipfile.ZipInfo("Zero-Sum-Orbit/"+f, date_time=(2026, 1, 1, 0, 0, 0))
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.external_attr = 0o100644 << 16
            with z.open(entry, "w") as dst, (candidate/f).open("rb") as src:
                shutil.copyfileobj(src, dst, 1024*1024)
    with zipfile.ZipFile(temporary) as z:
        require(len(z.infolist()) == len(wanted), "Unexpected archive entries")
        for f, digest in wanted.items():
            with z.open("Zero-Sum-Orbit/"+f) as fd:
                require(hashlib.file_digest(fd, "sha256").hexdigest() == digest, "ZIP mismatch: "+f)
    temporary.replace(output)
    record = {"version": v, "files": wanted, "sha256": sha(output), "bytes": output.stat().st_size}
    meta.write_text(json.dumps(record, ensure_ascii=False, indent=2), encoding="utf-8")
    return output, record


def gh(*args, capture=True):
    cli = ROOT / ".git/zero-sum/gh.exe"
    if not cli.is_file():
        cli = shutil.which("gh")
    require(cli, "Install GitHub CLI for release publication")
    env = dict(os.environ, GH_NO_UPDATE_NOTIFIER="1", GH_PROMPT_DISABLED="1", GH_HOST="github.com")
    result = subprocess.run([str(cli), *args], cwd=ROOT, env=env,
                            stdout=subprocess.PIPE if capture else None, check=True)
    return result.stdout.decode("utf-8").strip() if capture else ""


def public_path(name):
    if name in {".gitattributes", ".gitignore", ".gitmodules", "README.md", "SConstruct",
                "build/extension_api.json", "build/gdextension_interface.json",
                "third_party/godot-cpp", "third_party/scons-4.9.1-py3-none-any.whl", "docs/GITHUB.md"}:
        return True
    path = Path(name)
    if path.is_absolute() or ".." in path.parts or any(p.startswith(".") for p in path.parts):
        return False
    if name.startswith(("tests/legacy_dev64/", "godot/bin/", "godot/Data/", "tools/runtime/")):
        return False
    if name.startswith("docs/media/"):
        return name in {"docs/media/earth.png", "docs/media/menu.png"}
    if name.startswith("tools/"):
        return name in {
            "tools/build.py", "tools/build_profile.json", "tools/engine_version.json",
            "tools/engine_log.py", "tools/probe/probe_shared.hpp", "tools/probe/runtime_probe.cpp",
            "tools/setup.py", "tools/run.py", "tools/project_layout.py", "tools/verify_packages.py",
            "tools/github_sync.py", "tools/package.py", "tools/benchmark.py",
            "tools/collect_environment.py", "tools/capture_ui.py", "tools/capture_ui_suite.py",
            "tools/fetch_templates.py"}
    if not name.startswith(("godot/", "src/", "tests/", "third_party/nlohmann/",
                            "third_party/clipper2/", "third_party/polypartition/")):
        return False
    return path.name.startswith("LICENSE") or path.suffix.lower() in {
        ".cpp", ".hpp", ".inc", ".h", ".json", ".md", ".gd", ".tscn", ".tres", ".cfg",
        ".gdextension", ".godot", ".uid", ".cs", ".import", ".svg", ".txt",
        ".png", ".ttf", ".mp3", ".fnt", ".jpg", ".webp", ".ogg", ".wav"}


def preflight():
    require(git("branch", "--show-current") == "main", "Expected main")
    for mode in [(), ("--push",)]:
        require(git("remote", "get-url", *mode, "--all", "origin") == ORIGIN, "Unexpected Git destination")
    repo = json.loads(gh("api", f"repos/{REPO}"))
    require(str(repo["id"]) == "1493739803" and repo["full_name"] == REPO and
            repo["permissions"]["push"] and repo["default_branch"] == "main", "Repository mismatch")
    git("fetch", "--no-tags", "origin", "main", capture=False)
    git("merge-base", "--is-ancestor", "origin/main", "HEAD")
    require(git("config", "-f", ".gitmodules", "--get", "submodule.third_party/godot-cpp.url") ==
            "https://github.com/godotengine/godot-cpp.git", "Unexpected submodule URL")
    require(not git("-C", "third_party/godot-cpp", "status", "--porcelain", "-uno"), "Modified godot-cpp checkout")
    # Check the game source against the package that passed the local verification gate.
    source = read(verification_path())["packages"]["source"]
    packaged = archive_manifest(ROOT/source["path"], source["sha256"])
    files = {s for s in git("ls-files", "--cached", "--others", "--exclude-standard", "-z").split("\0") if s}
    private = re.compile(rb"(?i)(?:[a-z]:[/\\]+(?:users[/\\]|2-software[/\\])|codex[-]clipboard-|"
                         rb"github_pat_[a-z0-9_]{24,}|gh[pousr]_[a-z0-9]{24,}|"
                         rb"-----BEGIN [A-Z ]*PRIVATE KEY-----|AKIA[A-Z0-9]{16}|sk-[a-z0-9_-]{30,})")
    for name in sorted(files):
        path = ROOT / name
        require(public_path(name), "Review unapproved file before publishing: " + name)
        require(path.resolve() == path and not path.is_symlink(), "Noncanonical path: " + name)
        if not path.exists() or name == "third_party/godot-cpp":
            continue
        if name.startswith(("src/", "godot/", "tools/probe/")) or name == "SConstruct":
            require(name in packaged and sha(path) == packaged[name]["sha256"], "Source changed after packaging: " + name)
        if path.suffix.lower() not in {".png", ".ttf", ".jpg", ".webp", ".whl", ".mp3", ".ogg", ".wav"}:
            require(not private.search(path.read_bytes()), "Check for private data: " + name)
    for name in packaged:
        if name.startswith("src/") and Path(name).suffix in {".cpp", ".inc", ".hpp", ".h"}:
            require(name in files and (ROOT/name).is_file(), "Missing packaged code: " + name)
    require(git("rev-list", "--count", "origin/main..HEAD") in {"0", "1"}, "Review unpublished commits")
    if git("rev-parse", "HEAD") != git("rev-parse", "origin/main"):
        require(git("log", "-1", "--format=%s") == f"Publish Zero-Sum Orbit {version()}", "Review pending commit")
    return files


def stage(files):
    # Never replace another user's staged changes while building a publication commit.
    staged = set(filter(None, git("diff", "--cached", "--name-only", "-z").split("\0")))
    require(not staged or (staged <= files and not (staged & set(git("diff", "--name-only", "-z").split("\0")))),
            "Review partially staged changes first")
    git("-c", "core.safecrlf=false", "add", "-A", "--", *PUBLIC)
    require(set(filter(None, git("ls-files", "-z").split("\0"))) <= files, "Source changed while staging")
    git("lfs", "fsck", "--objects", "--pointers", "--dry-run")
    if git("diff", "--cached", "--name-only"):
        require(git("rev-parse", "HEAD") == git("rev-parse", "origin/main"), "Retry the pending push first")
        git("commit", "-q", "-m", f"Publish Zero-Sum Orbit {version()}")
    commit = git("rev-parse", "HEAD")
    git("push", "origin", "main:main", capture=False)
    require(git("ls-remote", "origin", "refs/heads/main").split()[0] == commit, "Remote main mismatch")
    return commit


def release_view(tag):
    records = json.loads(gh("api", f"repos/{REPO}/releases?per_page=100"))
    return next((r for r in records if r["tag_name"] == tag), None)


def release(commit, archive, record):
    v = record["version"]
    tag = "v" + v
    title = f"零和轨道 · Zero-Sum Orbit {v} (Windows x64)"
    notes = ("下载 Windows-x64.zip 并完整解压，启动 零和轨道.exe。升级前请先备份 Data 目录。\n\n"
             "Extract the Windows-x64 ZIP and launch 零和轨道.exe. Back up Data before upgrading.\n\n"
             f"SHA-256  \n{record['sha256']}\n")
    if not release_view(tag):
        gh("release", "create", tag, "-R", REPO, "--draft", "--target", commit,
           "--title", title, "--notes", notes)
    view = release_view(tag)
    require(view and view["tag_name"] == tag, "Release metadata not yet available. Retry the sync.")
    existing = [a for a in view["assets"] if a["name"] == archive.name]
    if not existing:
        require(view["draft"], "This version is already published. Choose a new version.")
        gh("release", "upload", tag, str(archive), "-R", REPO, capture=False)
    for delay in (0, 2, 5, 10):
        time.sleep(delay)
        view = release_view(tag)
        uploaded = [a for a in view["assets"] if a["name"] == archive.name and a["state"] == "uploaded"]
        if uploaded and uploaded[0].get("digest"):
            break
    require(len(uploaded) == 1, "Incomplete upload. Inspect the release draft before retrying.")
    item = uploaded[0]
    require(item["size"] == record["bytes"] and item.get("digest") == "sha256:" + record["sha256"],
            "Remote release size or SHA-256 mismatch")
    if view.get("draft"):
        require(len(view["assets"]) == 1, "Review unexpected draft files")
        require(git("ls-remote", "origin", "refs/heads/main").split()[0] == commit, "main advanced during upload")
        gh("release", "edit", tag, "-R", REPO, "--target", commit, "--draft=false", "--latest")
    tag_sha = git("ls-remote", "origin", "refs/tags/" + tag).split()[0]
    require(tag_sha == commit, "Published tag mismatch")
    public = json.loads(gh("api", f"repos/{REPO}/releases/tags/{tag}"))
    require(not public["draft"] and any(a.get("digest") == "sha256:" + record["sha256"] and
            a["name"] == archive.name for a in public["assets"]), "Final digest mismatch")
    return public["html_url"]


def sync():
    require(enabled(), "Publishing is not enabled for this checkout")
    OUT.mkdir(parents=True, exist_ok=True)
    lock = OUT / "sync.lock"
    with lock.open("a+b") as fd:
        import msvcrt
        msvcrt.locking(fd.fileno(), msvcrt.LK_NBLCK, 1)
        archive, record = make_player_zip()
        files = preflight()
        previous = release_view("v" + record["version"])
        if previous and not previous["draft"]:
            require(not git("status", "--porcelain", "-uall") and
                    git("rev-parse", "origin/main") == git("rev-parse", "HEAD"),
                    "The version already exists. Bump the game version before publishing changes.")
        commit = stage(files)
        url = release(commit, archive, record)
        record.update(commit=commit, release=url, checkedUTC=time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime()))
        (OUT/("published-"+version()+".json")).write_text(json.dumps(record, ensure_ascii=False, indent=2),
                                                         encoding="utf-8")
        print("GITHUB_SYNC_VERIFIED", commit, url)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="Check the verified inputs without publishing")
    args = parser.parse_args()
    if args.check:
        package, info = make_player_zip()
        files = preflight()
        print("Ready:", len(files), "source entries,", package, info["sha256"])
    else:
        sync()
