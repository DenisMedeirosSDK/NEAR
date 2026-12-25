"""near check: formatting, static analysis and the architecture rules."""

from __future__ import annotations

import os
import re
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import build, layers, toolchain
from .tidy_cache import TidyCache
from .common import ROOT, Result, new_log, rel, run

SOURCE_DIRS = ("engine", "game", "editor", "apps", "tests")
EXTENSIONS = {".h", ".hpp", ".cpp"}
_INCLUDE = re.compile(r'^\s*#\s*include\s*([<"])([^>"]+)[>"]', re.MULTILINE)


def source_files() -> list[Path]:
    result = run(["git", "ls-files", "--cached", "--others", "--exclude-standard", *SOURCE_DIRS], timeout=60)
    return [ROOT / line for line in result.output.splitlines() if Path(line).suffix in EXTENSIONS]


def _owner(relative: str) -> tuple[str, set[str]] | None:
    """Folder that owns the file and the engine modules it may include."""
    parts = relative.split("/")
    if parts[0] == "engine" and len(parts) > 2:
        module = parts[1]
        if module not in layers.ENGINE:
            return f"engine/{module}", set()
        return f"engine/{module}", layers.ENGINE[module] | {module}
    for folder, allowed in layers.OTHER.items():
        if relative.startswith(folder + "/"):
            return folder, allowed
    return None


def check_layers(files: list[Path]) -> list[str]:
    problems = []
    for path in files:
        problems += layer_problems(rel(path), path.read_text(encoding="utf-8", errors="replace"))
    return problems


def layer_problems(relative: str, text: str) -> list[str]:
    """Problems in one file, given its path relative to the repository."""
    problems: list[str] = []
    owner = _owner(relative)
    if owner is None:
        return problems
    folder, allowed = owner
    if folder.startswith("engine/") and folder.split("/")[1] not in layers.ENGINE:
        problems.append(f"{relative}: module '{folder}' is not in tools/nearlib/layers.py; add it there and "
                        f"in docs/ARQUITETURA.md")
        return problems
    for match in _INCLUDE.finditer(text):
        line = text.count("\n", 0, match.start()) + 1
        kind, header = match.groups()
        if kind == '"':
            module = header.split("/")[0]
            if module == "game":
                game_folder = "/".join(header.split("/")[:2])
                allowed_game = layers.GAME.get(folder, set())
                if game_folder not in allowed_game:
                    problems.append(f"{relative}:{line}: {folder} may not include \"{header}\"; allowed game "
                                    f"folders: {', '.join(sorted(allowed_game)) or 'none'}")
            elif module == "editor" and folder not in layers.EDITOR:
                problems.append(f"{relative}:{line}: {folder} may not include \"{header}\"; allowed in: "
                                f"{', '.join(sorted(layers.EDITOR))}")
            elif module in layers.ENGINE and module not in allowed:
                problems.append(f"{relative}:{line}: {folder} may not include \"{header}\"; allowed modules: "
                                f"{', '.join(sorted(allowed)) or 'none'}")
            continue
        for prefix, owners in layers.THIRD_PARTY.items():
            if header.startswith(prefix) and not any(folder == o or folder.startswith(o + "/") for o in owners):
                where = ", ".join(sorted(owners)) or "nowhere (see FERRAMENTAL.md)"
                problems.append(f"{relative}:{line}: <{header}> may only be included in {where}")
    # The logger itself has to write to the console somehow.
    if folder.startswith(("engine/", "game")) and relative not in layers.BANNED_EXEMPT:
        for pattern, reason in layers.BANNED.items():
            for found in re.finditer(pattern, text):
                line = text.count("\n", 0, found.start()) + 1
                problems.append(f"{relative}:{line}: {reason}")
    return problems


def check_format(files: list[Path], env: dict, fix: bool) -> list[str]:
    tool = toolchain.find_tool("clang-format", env)
    if not tool:
        return ["clang-format not found; run: python tools/near.py doctor"]
    # In a file: in a folder with a long name, all of the paths are more than Windows takes in a command line.
    # Each run has its own: another one may be checking other files at the same time.
    with tempfile.TemporaryDirectory(prefix="near-format-") as folder:
        listed = Path(folder) / "files.txt"
        listed.write_text("\n".join(map(str, files)), encoding="utf-8")
        action = ["-i"] if fix else ["--dry-run", "--Werror"]
        result = run([tool, *action, f"--files={listed}"], env=env, timeout=300)
    if fix:
        return []
    bad = sorted({rel(Path(m)) for m in re.findall(r"^(.+?):\d+:\d+: (?:error|warning)", result.output, re.M)})
    return [f"{name}: not formatted; run: python tools/near.py check --fix" for name in bad]


def check_tidy(files: list[Path], env: dict, log: Path) -> list[str]:
    tool = toolchain.find_tool("clang-tidy", env)
    if not tool:
        return ["clang-tidy not found; run: python tools/near.py doctor"]
    # The clang preset: its compile commands are the ones clang-tidy understands best.
    built = build.build_preset("clang", env)
    if not built.ok:
        return [f"clang-tidy needs the clang preset to build: {built.summary}"]
    database = build.build_dir("clang")
    units = [f for f in files if f.suffix == ".cpp"]
    cache = TidyCache(database, Path(tool), env)

    def tidy(path: Path) -> list[str]:
        key = cache.key(path)
        if cache.is_clean(key):
            return []
        result = run([tool, "-p", str(database), "--quiet", str(path)], env=env, timeout=600)
        found = []
        for line in result.output.splitlines():
            match = re.match(r"^(.+?):(\d+):\d+: (?:error|warning): (.+)$", line)
            if match and (ROOT / "engine" in Path(match[1]).parents or not Path(match[1]).is_absolute()
                          or any(ROOT / d in Path(match[1]).parents for d in SOURCE_DIRS)):
                found.append(f"{rel(Path(match[1]))}:{match[2]}: {match[3]}")
        if not result.ok and not found:
            found.append(f"{rel(path)}: clang-tidy failed: {result.output.strip()[-300:]}")
        with log.open("a", encoding="utf-8") as f:
            f.write(result.output)
        if not found:
            cache.add_clean(key)
        return found

    # Every core on a CI runner, which does nothing else; half of them here, so the machine stays usable.
    cores = os.cpu_count() or 2
    with ThreadPoolExecutor(max_workers=cores if os.environ.get("CI") else max(1, cores // 2)) as pool:
        problems = [p for chunk in pool.map(tidy, units) for p in chunk]
    cache.save()
    return sorted(set(problems))


def check_assets(env: dict, fix: bool, log: Path, preset: str) -> list[str]:
    """Scenes and prefabs load, every JSON file in assets/ is canonical, and the rest can be cooked. Runs the engine's own loader."""
    from .sim import ASSETS, app_exe, cook_assets  # sim imports build; imported here to keep module loading simple

    if not ASSETS.is_dir():
        return []
    built = build.build_preset(preset, env)
    if not built.ok:
        return [f"checking assets needs the {preset} preset to build: {built.summary}"]
    command = [str(app_exe("near_headless", preset)), "--check-assets", "assets"] + (["--fix"] if fix else [])
    result = run(command, env=env, log=log, timeout=300, cwd=ROOT)
    problems = [line.strip() for line in result.output.splitlines()
                if line.strip() and not line.startswith("rewrote ") and "asset files checked" not in line]
    if not result.ok and not problems:
        problems = [f"asset check failed with code {result.code}: {result.output.strip()[-300:]}"]
    problems += cook_assets(preset, env, log)[0]
    # After cooking: documents show pictures.
    result = run([str(app_exe("near_shot", preset)), "--check-documents"], env=env, log=log, timeout=300, cwd=ROOT)
    found = [line.strip() for line in result.output.splitlines() if line.strip()]
    return problems + (found or ([] if result.ok else [f"document check failed with code {result.code}"]))


def check(args) -> Result:
    log = new_log("check")
    files = source_files()
    env = build.environment()
    sections: dict[str, list[str]] = {}
    seconds: dict[str, float] = {}

    def timed(name: str, work) -> None:
        start = time.monotonic()
        sections[name] = work()
        seconds[name] = time.monotonic() - start

    timed("layers", lambda: check_layers(files))
    if not args.no_format:
        timed("format", lambda: check_format(files, env, args.fix))
    if not args.no_assets:
        # With clang-tidy on, the clang preset is built anyway: one build instead of two.
        timed("assets", lambda: check_assets(env, args.fix, log, "dev" if args.no_tidy else "clang"))
    if not args.no_tidy:
        timed("tidy", lambda: check_tidy(files, env, log))
    details = [problem for problems in sections.values() for problem in problems]
    times = ", ".join(f"{name} {seconds[name]:.0f} s" for name in sections)
    if details:
        summary = ", ".join(f"{name} {len(problems)}" for name, problems in sections.items())
        return Result(False, f"{len(details)} problem(s): {summary}", details[:50], {"problems": details}, log)
    return Result(True, f"{len(files)} files clean ({times})", data={"files": len(files), "seconds": seconds},
                  log=log)

