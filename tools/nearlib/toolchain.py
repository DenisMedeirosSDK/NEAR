"""Locates compilers and builds the environment they need."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
from pathlib import Path

from .common import IS_WINDOWS, NEAR_DIR, NearError, run

# vcvars picks an older toolset by default on machines with several installed, so the version is explicit.
# Keep in sync with cmake/triplets.
MSVC_TOOLSET = "14.44"


def vswhere() -> Path | None:
    base = os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)")
    path = Path(base) / "Microsoft Visual Studio" / "Installer" / "vswhere.exe"
    return path if path.exists() else None


def find_visual_studio() -> Path | None:
    """Newest Visual Studio installation that contains the required toolset."""
    tool = vswhere()
    if not tool:
        return None
    result = run([str(tool), "-all", "-products", "*", "-sort", "-property", "installationPath", "-utf8"],
                 timeout=30)
    for line in result.output.splitlines():
        root = Path(line.strip())
        if line.strip() and any((root / "VC" / "Tools" / "MSVC").glob(f"{MSVC_TOOLSET}.*/bin/Hostx64/x64/cl.exe")):
            return root
    return None


def _msvc_environment(vs: Path) -> dict[str, str]:
    """Variables that vcvars adds or changes. Cached, because vcvars takes seconds."""
    vcvars = vs / "VC" / "Auxiliary" / "Build" / "vcvars64.bat"
    key = f"{vcvars}|{MSVC_TOOLSET}|{vcvars.stat().st_mtime_ns}|{os.environ.get('PATH', '')}"
    cache = NEAR_DIR / "msvc_env.json"
    if cache.exists():
        try:
            saved = json.loads(cache.read_text(encoding="utf-8"))
            if saved["key"] == key:
                return saved["env"]
        except (ValueError, KeyError):
            pass

    base = {k: v for k, v in os.environ.items()}
    base["PATH"] = f"{vswhere().parent};{base.get('PATH', '')}"
    marker = "NEAR_ENV_BEGIN"
    # A single string on purpose: cmd.exe has its own quoting rules and list2cmdline breaks them.
    command = f'cmd.exe /d /s /c ""{vcvars}" -vcvars_ver={MSVC_TOOLSET} && echo {marker} && set"'
    proc = subprocess.run(command, env=base, capture_output=True, timeout=120, check=False,
                          stdin=subprocess.DEVNULL)
    text = proc.stdout.decode("oem", errors="replace")
    if proc.returncode != 0 or marker not in text:
        raise NearError(f"vcvars64.bat failed for toolset {MSVC_TOOLSET}:\n{text[-800:]}")
    before = {k.upper(): v for k, v in os.environ.items()}
    changed = {}
    for line in text.split(marker, 1)[1].splitlines():
        name, sep, value = line.partition("=")
        # Only the difference is stored, so no unrelated user variable ends up on disk.
        if sep and name and before.get(name.upper()) != value:
            changed[name.upper()] = value
    if not changed.get("VCTOOLSVERSION", "").startswith(MSVC_TOOLSET):
        raise NearError(f"vcvars activated toolset {changed.get('VCTOOLSVERSION')}, expected {MSVC_TOOLSET}")
    changed.pop("PROMPT", None)
    cache.parent.mkdir(parents=True, exist_ok=True)
    cache.write_text(json.dumps({"key": key, "env": changed}, indent=1), encoding="utf-8")
    return changed


def build_environment() -> dict[str, str]:
    """Process environment with compilers reachable."""
    env = {(k.upper() if IS_WINDOWS else k): v for k, v in os.environ.items()}
    if not IS_WINDOWS:
        return env
    vs = find_visual_studio()
    if not vs:
        raise NearError(
            f"MSVC {MSVC_TOOLSET} not found. In the Visual Studio Installer add the individual component "
            f"'MSVC v143 - VS 2022 C++ x64/x86 build tools (v{MSVC_TOOLSET})'.")
    env.update(_msvc_environment(vs))
    llvm = vs / "VC" / "Tools" / "Llvm" / "x64" / "bin"
    # First in PATH so that clang-format and clang-tidy have the same version on every Windows machine.
    env["PATH"] = f"{llvm};{env['PATH']}"
    env["VSLANG"] = "1033"  # English diagnostics when the language pack is present
    return env


def find_tool(name: str, env: dict[str, str]) -> str | None:
    return shutil.which(name, path=env.get("PATH", ""))
