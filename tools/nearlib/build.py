"""near setup, build and test."""

from __future__ import annotations

import json
import os
import re
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import toolchain
from .common import IS_WINDOWS, NEAR_DIR, ROOT, NearError, ProcessResult, Result, new_log, rel, run

VCPKG_DIR = NEAR_DIR / "vcpkg"
VCPKG_URL = "https://github.com/microsoft/vcpkg"
MAX_ERRORS = 20

# Path, position and message as printed by MSVC, clang-cl, gcc and clang.
_DIAGNOSTIC = re.compile(
    r"^(?P<file>(?:[A-Za-z]:)?[^\s:(][^:(]*?)(?:\((?P<l1>\d+)(?:,(?P<c1>\d+))?\)|:(?P<l2>\d+):(?P<c2>\d+))"
    r"\s*:\s*(?P<kind>(?:fatal )?error|warning)(?: (?P<code>[A-Z]+\d+))?\s*:\s*(?P<msg>.+)$")
_LINKER = re.compile(r"(error LNK\d+|undefined reference|undefined symbol|multiple definition|duplicate symbol|"
                     r"unresolved external|ld\.lld: error|lld-link: error|ld returned)")

# slangc spreads one error over lines: message, position, source and a caret line that often explains it.
_SLANG = re.compile(r"^error\[(?P<code>\w+)\]: (?P<msg>.+)\n\s*--> (?P<file>.+?):(?P<line>\d+):\d+"
                    r"(?:\n\s*\|\s*\n.*\n\s*\|\s*\^+ ?(?P<why>.*))?", re.MULTILINE)


def preset_names() -> list[str]:
    presets = json.loads((ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
    host = "Windows" if IS_WINDOWS else "Linux"

    def available(preset: dict) -> bool:
        condition = preset.get("condition")
        if not condition:
            return True
        equal = condition["lhs"].replace("${hostSystemName}", host) == condition["rhs"]
        return equal if condition["type"] == "equals" else not equal

    return [p["name"] for p in presets["configurePresets"] if not p.get("hidden") and available(p)]


def build_dir(preset: str) -> Path:
    return NEAR_DIR / "build" / preset


def environment() -> dict[str, str]:
    env = toolchain.build_environment()
    # vcvars points VCPKG_ROOT at the copy bundled with Visual Studio, which is not the pinned one.
    env["VCPKG_ROOT"] = str(VCPKG_DIR)
    env["VCPKG_DISABLE_METRICS"] = "1"
    return env


def baseline() -> str:
    return json.loads((ROOT / "vcpkg.json").read_text(encoding="utf-8"))["builtin-baseline"]


def vcpkg_ready() -> bool:
    stamp = VCPKG_DIR / ".near_baseline"
    return stamp.exists() and stamp.read_text(encoding="utf-8").strip() == baseline()


def ensure_vcpkg(env: dict, log: Path) -> None:
    """Checks out vcpkg at the commit pinned in vcpkg.json and builds its tool."""
    if vcpkg_ready():
        return
    if problem := toolchain.folder_problem(str(ROOT)):
        raise NearError(problem)
    commit = baseline()
    VCPKG_DIR.mkdir(parents=True, exist_ok=True)
    git = ["git", "-C", str(VCPKG_DIR)]
    if not (VCPKG_DIR / ".git").exists():
        _require(run([*git, "init", "-q"], env=env, log=log), "git init for vcpkg", log)
    # Only the pinned commit: the full history is over a gigabyte and nothing needs it.
    _require(run([*git, "fetch", "--depth", "1", VCPKG_URL, commit], env=env, log=log, timeout=900),
             "download of vcpkg", log)
    _require(run([*git, "-c", "core.autocrlf=false", "checkout", "-q", "--force", commit], env=env, log=log),
             "checkout of vcpkg", log)
    script = VCPKG_DIR / ("bootstrap-vcpkg.bat" if IS_WINDOWS else "bootstrap-vcpkg.sh")
    _require(run([str(script), "-disableMetrics"], env=env, cwd=VCPKG_DIR, log=log, timeout=900),
             "vcpkg bootstrap", log)
    (VCPKG_DIR / ".near_baseline").write_text(commit, encoding="utf-8")


def _require(result: ProcessResult, what: str, log: Path) -> None:
    if not result.ok:
        tail = "\n".join(result.output.strip().splitlines()[-25:])
        raise NearError(f"{what} failed:\n{tail}\nfull log: {rel(log)}")


def parse_errors(output: str) -> list[str]:
    """Distinct compiler and linker errors, in order of appearance."""
    found: dict[str, None] = {}
    # MSVC reports a warning promoted to error as C2220 and only then the warning itself, which is the real cause.
    promoted = " C2220" in output
    for line in output.splitlines():
        match = _DIAGNOSTIC.match(line.strip())
        if match and (match["code"] == "C2220" or (match["kind"] == "warning" and not promoted)):
            continue
        if match:
            path = Path(match["file"])
            if not path.is_absolute():
                path = (ROOT / ".near" / "build" / "x" / path)  # ninja prints paths relative to the build dir
            line_no = match["l1"] or match["l2"]
            code = f" {match['code']}" if match["code"] else ""
            found.setdefault(f"{rel(path)}:{line_no}: {match['kind']}{code}: {match['msg'].strip()}")
        elif _LINKER.search(line):
            found.setdefault(line.strip())
    for match in _SLANG.finditer(output.replace("\r\n", "\n")):
        why = f" ({match['why'].strip()})" if match["why"] else ""
        found.setdefault(f"{rel(Path(match['file']))}:{match['line']}: error {match['code']}: {match['msg']}{why}")
    return list(found)


def _failure(result: ProcessResult, what: str, log: Path) -> Result:
    errors = parse_errors(result.output)
    if result.timed_out:
        return Result(False, f"{what} timed out after {result.seconds:.0f} s", [], {}, log)
    if not errors:
        errors = result.output.strip().splitlines()[-30:]
        return Result(False, f"{what} failed", errors, {"errors": errors}, log)
    shown = errors[:MAX_ERRORS]
    if len(errors) > MAX_ERRORS:
        shown.append(f"... and {len(errors) - MAX_ERRORS} more in the log")
    return Result(False, f"{what} failed with {len(errors)} error(s)", shown, {"errors": errors}, log)


def choose_preset_in_visual_studio(root: Path = ROOT) -> None:
    """The first time it opens the folder, Visual Studio picks the first preset in alphabetical order: asan, which
    compiles every library again. It keeps what the person chose in this file, so one that exists is left alone."""
    chosen = root / ".vs" / "ProjectSettings.json"
    if IS_WINDOWS and not chosen.exists():
        chosen.parent.mkdir(exist_ok=True)
        chosen.write_text('{\n  "CurrentProjectSetting": "dev"\n}\n', encoding="utf-8")


def configure(preset: str, env: dict, log: Path) -> Result | None:
    """Returns a failed Result, or None when configured."""
    ensure_vcpkg(env, log)
    choose_preset_in_visual_studio()
    # The first time compiles every library: 25 minutes with 14 cores, and more than an hour with four.
    result = run(["cmake", "--preset", preset], env=env, log=log, timeout=4 * 3600)
    return None if result.ok else _failure(result, f"configure ({preset})", log)


def setup(args) -> Result:
    log = new_log("setup")
    env = environment()
    ensure_vcpkg(env, log)
    for preset in args.preset or ["dev"]:
        failed = configure(preset, env, log)
        if failed:
            return failed
    return Result(True, f"vcpkg {baseline()[:10]} and presets configured: {', '.join(args.preset or ['dev'])}",
                  log=log)


def build_preset(preset: str, env: dict) -> Result:
    log = new_log(f"build-{preset}")
    # Once configured, ninja reruns CMake by itself when a CMake file changes.
    if not (build_dir(preset) / "build.ninja").exists() or not vcpkg_ready():
        failed = configure(preset, env, log)
        if failed:
            return failed
    # In CI, where a round takes half an hour, go on after an error to report all of them at once.
    keep_going = ["--", "-k", "0"] if os.environ.get("CI") else []
    result = run(["cmake", "--build", "--preset", preset, *keep_going], env=env, log=log, timeout=3600)
    if not result.ok:
        return _failure(result, f"build ({preset})", log)
    return Result(True, f"build ({preset}) in {result.seconds:.1f} s", data={"seconds": round(result.seconds, 2)},
                  log=log)


def build(args) -> Result:
    return build_preset(args.preset, environment())


def _summarize_doctest(output: str) -> list[str]:
    """Failure blocks only. Passing tests are not worth the reader's time."""
    blocks = re.split(r"^={10,}$", output, flags=re.MULTILINE)
    return [b.strip() for b in blocks if "ERROR" in b]


def _run_cli_tests() -> ProcessResult:
    return run([sys.executable, "-m", "unittest", "discover", "-s", str(ROOT / "tools" / "tests")],
               env=dict(os.environ), log=new_log("test-cli"), timeout=120)


def test(args) -> Result:
    env = environment()
    built = build_preset(args.preset, env)
    if not built.ok:
        return built
    log = new_log(f"test-{args.preset}")
    exe = build_dir(args.preset) / "bin" / ("near_tests.exe" if IS_WINDOWS else "near_tests")
    cmd = [str(exe), "--no-colors"]
    if args.filter:
        cmd.append(f"--test-case=*{args.filter}*")
    with ThreadPoolExecutor() as pool:
        tools = None if args.filter else pool.submit(_run_cli_tests)
        result = run(cmd, env=env, log=log, timeout=args.timeout)
        tools = tools and tools.result()
    counts = re.search(r"test cases:\s*(\d+)\s*\|\s*(\d+) passed\s*\|\s*(\d+) failed", result.output)
    ran = int(counts[1]) if counts else 0
    details = _summarize_doctest(result.output)
    if not result.ok:
        reason = "timed out" if result.timed_out else (
            f"{counts[3]} of {ran} failed" if counts else f"crashed with code {result.code}")
        if not details:
            details = result.output.strip().splitlines()[-30:]
        return Result(False, f"tests ({args.preset}): {reason}", details, {"ran": ran}, log)
    if ran == 0:
        # A typo in the filter must not look like success.
        return Result(False, f"no test matches '{args.filter}'", log=log)
    if tools and not tools.ok:
        return Result(False, "tests of the near CLI failed", tools.output.strip().splitlines()[-30:], log=log)
    seconds = max(result.seconds, tools.seconds if tools else 0)
    return Result(True, f"tests ({args.preset}): {ran} passed in {seconds:.1f} s",
                  data={"ran": ran, "seconds": round(seconds, 2)}, log=log)

