"""Classify one verified Windows startup diagnostic without editing raw logs.

This does not suppress engine output or change TLS/certificate configuration.
Every other engine error remains a failure for the calling test runner.
"""
from __future__ import annotations

import json
import re


_ANSI = re.compile(r"\x1b\[[0-?]*[ -/]*[@-~]")
_CA_ERROR = "ERROR: Failed to read the root certificate store."
_CA_CONTEXT = re.compile(
    r"at: get_system_ca_certificates \(platform/windows/os_windows\.cpp:[0-9]+\)")
_START_MARKERS = ("MOONFLIGHT_PROBE_SESSION", "MOONFLIGHT_READY", "MOONFLIGHT_CPP_READY")


def classify_engine_log(output: str) -> dict:
    """Allow one exact, attributed CA-store error before application startup.

    Duplicate messages, missing/different attribution, and errors after either
    application startup marker are never classified as platform diagnostics.
    Line numbers refer to the original, unmodified combined stdout/stderr log.
    """
    raw_lines = output.splitlines()
    lines = [_ANSI.sub("", line).strip() for line in raw_lines]
    candidates = [index for index, line in enumerate(lines) if line == _CA_ERROR]
    first_start = next((index for index, line in enumerate(lines)
                        if line.startswith(_START_MARKERS)), len(lines))
    allowed = None
    if len(candidates) == 1:
        index = candidates[0]
        if (index < first_start and index + 1 < len(lines)
                and _CA_CONTEXT.fullmatch(lines[index + 1])):
            allowed = index
    diagnostics = []
    if allowed is not None:
        diagnostics.append({
            "kind": "windows_root_certificate_store_unavailable_at_engine_startup",
            "message": lines[allowed], "context": lines[allowed + 1],
            "logLine": allowed + 1, "occurrences": 1,
            "classification": "platform_diagnostic; TLS was not tested or reconfigured",
        })
    errors = [raw_lines[index] for index, line in enumerate(lines)
              if line.startswith(("ERROR:", "SCRIPT ERROR:")) and index != allowed]
    return {"engineErrors": errors, "platformDiagnostics": diagnostics}


def has_passed_self_test(output: str) -> bool:
    """Require one complete top-level self-test report with passed=true."""
    prefix = "MOONFLIGHT_SELF_TEST "
    reports = [_ANSI.sub("", line).strip()[len(prefix):]
               for line in output.splitlines()
               if _ANSI.sub("", line).strip().startswith(prefix)]
    if len(reports) != 1:
        return False
    try:
        document = json.loads(reports[0])
    except (ValueError, TypeError):
        return False
    return isinstance(document, dict) and document.get("passed") is True
