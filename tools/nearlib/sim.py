"""near sim: runs a scene without window or GPU and writes the final state."""

from __future__ import annotations

from pathlib import Path

from . import build
from .common import IS_WINDOWS, OUT_DIR, ROOT, NearError, Result, new_log, rel, run

ASSETS = ROOT / "assets"


def headless_exe(preset: str) -> Path:
    return build.build_dir(preset) / "bin" / ("near_headless.exe" if IS_WINDOWS else "near_headless")


def resolve_scene(name: str) -> Path:
    """Accepts a path, or a name under assets/ or assets/scenes/, with or without .json."""
    candidates = [Path(name), ASSETS / name, ASSETS / "scenes" / name]
    candidates += [c.with_name(c.name + ".json") for c in candidates if c.suffix != ".json"]
    for candidate in candidates:
        if candidate.is_file():
            return candidate.resolve()
    scenes = sorted(p.relative_to(ASSETS).as_posix() for p in (ASSETS / "scenes").glob("*.json"))
    raise NearError(f"scene '{name}' not found; scenes in assets/: {', '.join(scenes) or 'none'}")


def run_headless(preset: str, arguments: list[str], log_name: str, timeout: float) -> tuple[Result | None, str]:
    """Builds and runs near_headless. Returns (failure, stdout); failure is None on success."""
    env = build.environment()
    built = build.build_preset(preset, env)
    if not built.ok:
        return built, ""
    log = new_log(log_name)
    result = run([str(headless_exe(preset)), *arguments], env=env, log=log, timeout=timeout)
    if result.timed_out:
        return Result(False, f"near_headless timed out after {result.seconds:.0f} s", log=log), result.output
    if not result.ok:
        lines = [line for line in result.output.strip().splitlines() if line.strip()]
        return Result(False, f"near_headless failed with code {result.code}", lines[-30:], log=log), result.output
    return None, result.output


def sim(args) -> Result:
    scene = resolve_scene(args.scene)
    dump = Path(args.dump).resolve() if args.dump else OUT_DIR / "sim" / f"{scene.stem}.json"
    arguments = ["--scene", str(scene), "--ticks", str(args.ticks), "--seed", str(args.seed), "--dump", str(dump)]
    failure, output = run_headless(args.preset, arguments, "sim", args.timeout)
    if failure:
        return failure
    summary = output.strip().splitlines()[-1] if output.strip() else "no output"
    return Result(True, f"{rel(scene)}: {summary}", [f"dump: {rel(dump)}"],
                  {"scene": rel(scene), "dump": rel(dump), "ticks": args.ticks})
