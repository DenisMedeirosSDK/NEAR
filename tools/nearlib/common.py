"""Shared helpers: paths, process execution and result reporting."""

from __future__ import annotations

import json
import os
import signal
import subprocess
import sys
import time
from dataclasses import dataclass, field
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
NEAR_DIR = ROOT / ".near"
OUT_DIR = NEAR_DIR / "out"
IS_WINDOWS = os.name == "nt"


class NearError(Exception):
    """Expected failure. The message must tell the reader how to fix it."""


@dataclass
class Result:
    """Outcome of a command. `data` is what --json prints."""

    ok: bool
    summary: str
    details: list[str] = field(default_factory=list)
    data: dict = field(default_factory=dict)
    log: Path | None = None

    def emit(self, command: str, as_json: bool) -> int:
        if as_json:
            payload = {"command": command, "ok": self.ok, "summary": self.summary, "details": self.details}
            payload.update(self.data)
            if self.log:
                payload["log"] = rel(self.log)
            print(json.dumps(payload, ensure_ascii=False, indent=2))
        else:
            for line in self.details:
                print(line)
            print(f"{'OK' if self.ok else 'FAIL'}: {self.summary}")
            if self.log:
                print(f"log: {rel(self.log)}")
        return 0 if self.ok else 1


@dataclass
class ProcessResult:
    code: int
    output: str
    seconds: float
    timed_out: bool = False

    @property
    def ok(self) -> bool:
        return self.code == 0 and not self.timed_out


def rel(path: Path) -> str:
    try:
        return path.resolve().relative_to(ROOT).as_posix()
    except ValueError:
        return str(path)


def _kill_tree(proc: subprocess.Popen) -> None:
    # Killing only the parent would leave ninja and the compilers running.
    if IS_WINDOWS:
        subprocess.run(["taskkill", "/F", "/T", "/PID", str(proc.pid)], capture_output=True, check=False)
    else:
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass


def _decode(raw: bytes) -> str:
    # Line by line: our programs write UTF-8, but MSVC writes in the console code page.
    lines = []
    for line in raw.replace(b"\r\n", b"\n").split(b"\n"):
        try:
            lines.append(line.decode("utf-8"))
        except UnicodeDecodeError:
            lines.append(line.decode("oem" if IS_WINDOWS else "latin-1", errors="replace"))
    return "\n".join(lines)


def run(cmd: list[str], *, env: dict | None = None, cwd: Path = ROOT, timeout: float | None = 600,
        log: Path | None = None) -> ProcessResult:
    """Runs a process, capturing merged output. Appends to `log` when given. timeout=None waits forever."""
    start = time.monotonic()
    try:
        proc = subprocess.Popen(cmd, cwd=cwd, env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT, start_new_session=not IS_WINDOWS)
    except FileNotFoundError:
        raise NearError(f"program not found: {cmd[0]}. Run: python tools/near.py doctor") from None
    timed_out = False
    try:
        raw, _ = proc.communicate(timeout=timeout)
    except subprocess.TimeoutExpired:
        timed_out = True
        _kill_tree(proc)
        raw, _ = proc.communicate()
    output = _decode(raw)
    if timed_out:
        output += f"\n[near] killed after {timeout:.0f} s\n"
    if log:
        log.parent.mkdir(parents=True, exist_ok=True)
        with log.open("a", encoding="utf-8", newline="\n") as f:
            f.write(f"$ {subprocess.list2cmdline([str(c) for c in cmd])}\n{output}\n")
    return ProcessResult(proc.returncode, output, time.monotonic() - start, timed_out)


def new_log(name: str) -> Path:
    path = OUT_DIR / f"{name}.log"
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text("", encoding="utf-8")
    return path


def setup_stdio() -> None:
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8", errors="replace")
