"""Resolve optional local runtime placement without changing offline bundle defaults."""
from pathlib import Path
import json
import os


GAME_NAME = "零和轨道"
GAME_EXE = GAME_NAME + ".exe"
GAME_PCK = GAME_NAME + ".pck"
# Older isolated exports remain valid for baseline comparisons.
EXPORT_NAMES = {GAME_EXE.casefold(), "moonflight.exe"}


def configured_standalone_executable(root: Path) -> Path | None:
    config = root / "project_layout.json"
    if not config.is_file():
        return None
    document = json.loads(config.read_text(encoding="utf-8-sig"))
    if not isinstance(document, dict):
        raise ValueError("project_layout.json must contain a JSON object")
    value = document.get("standaloneExecutable")
    if value is None:
        return None
    if not isinstance(value, str) or not value.strip():
        raise ValueError("project_layout.json standaloneExecutable must be a nonempty path")
    executable = (root / value).resolve()
    if executable.name.casefold() != GAME_EXE.casefold():
        raise ValueError("project_layout.json standaloneExecutable must name 零和轨道.exe")
    return executable


def standalone_executable(root: Path) -> Path:
    return configured_standalone_executable(root) or root / "dist/windows" / GAME_EXE


def allowed_export_directory(root: Path, directory: Path) -> bool:
    directory = directory.resolve()
    configured = configured_standalone_executable(root)
    return directory.is_relative_to((root / "dist").resolve()) or (
        configured is not None and directory == configured.parent)


def allowed_candidate_executable(root: Path, executable: Path) -> bool:
    executable = executable.resolve()
    configured = configured_standalone_executable(root)
    if configured is not None and executable == configured:
        return True
    dist = (root / "dist").resolve()
    return (executable.name.casefold() in EXPORT_NAMES and executable.parent != dist
            and executable.is_relative_to(dist)
            and not any(executable.is_relative_to(dist / name)
                        for name in ("windows", "windows-debug")))


def artifact_path(root: Path, path: Path) -> str:
    return Path(os.path.relpath(path, root)).as_posix()
