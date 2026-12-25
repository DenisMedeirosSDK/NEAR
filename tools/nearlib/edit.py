"""near edit: the editor, in a window or in one picture."""

from __future__ import annotations

from pathlib import Path

from . import build, watch
from .common import NEAR_DIR, OUT_DIR, ROOT, NearError, Result, new_log, rel, run
from .sim import ASSETS, app_exe, cook_assets, game_folders, report_environment, resolve_scene


def edit(args) -> Result:
    scene = resolve_scene(args.scene)
    if not scene.is_relative_to(ASSETS):
        raise NearError(f"the editor opens scenes of assets/, and '{rel(scene)}' is not there")
    env = build.environment()
    log = new_log("edit")
    # Before building, so what changes meanwhile is seen. The game may be open too, with a watcher of its own.
    watcher = watch.Watcher(args.preset, env, log, folder=NEAR_DIR / "watch_editor")
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    problems, _ = cook_assets(args.preset, env, log)
    if problems:
        return Result(False, "the assets could not be cooked", problems, log=log)
    picture = None
    if args.shot is not None:
        picture = Path(args.shot).resolve() if args.shot else OUT_DIR / "edit" / f"{scene.stem}.png"
        picture.parent.mkdir(parents=True, exist_ok=True)
    limited = picture is not None or args.frames is not None
    command = [str(app_exe("near_editor", args.preset)), "--scene", scene.relative_to(ASSETS).as_posix(),
               "--size", args.size, "--cache", rel(NEAR_DIR / "cache"),
               *(["--select", args.select] if args.select else []),
               *(["--shot", str(picture)] if picture else []),
               *(["--frames", str(args.frames)] if args.frames is not None else []),
               *(["--video-driver", args.video_driver] if args.video_driver else []),
               *watch.argument(watcher),
               "--game", str(app_exe("near_game", args.preset)), "--drafts", rel(NEAR_DIR / "drafts"),
               "--", *game_folders()]
    env = {**env, **report_environment(args.preset)}
    with watcher:
        result = run(command, env=env, log=log, timeout=args.timeout if limited else None, cwd=ROOT)
    lines = [line for line in result.output.strip().splitlines() if line.strip()]
    if result.timed_out:
        return Result(False, f"near_editor timed out after {result.seconds:.0f} s", log=log)
    if not result.ok:
        return Result(False, f"near_editor failed with code {result.code}", lines[-30:], log=log)
    return Result(True, f"{rel(scene)}: {lines[-1] if lines else 'done'}",
                  [f"picture: {rel(picture)}"] if picture else [],
                  {"scene": rel(scene), **({"picture": rel(picture)} if picture else {})}, log=log)
