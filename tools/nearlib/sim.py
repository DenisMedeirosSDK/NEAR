"""near sim: runs a scene without window or GPU and writes the final state."""

from __future__ import annotations

import json
import socket
import subprocess
import time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from . import build
from .common import IS_WINDOWS, NEAR_DIR, OUT_DIR, ROOT, NearError, Result, new_log, rel, run

ASSETS = ROOT / "assets"
COOKED = NEAR_DIR / "cooked"


def app_exe(name: str, preset: str) -> Path:
    return build.build_dir(preset) / "bin" / (f"{name}.exe" if IS_WINDOWS else name)


def resolve_scene(name: str) -> Path:
    """Accepts a path, or a name under assets/ or assets/scenes/, with or without .json."""
    candidates = [Path(name), ASSETS / name, ASSETS / "scenes" / name]
    candidates += [c.with_name(c.name + ".json") for c in candidates if c.suffix != ".json"]
    for candidate in candidates:
        if candidate.is_file():
            return candidate.resolve()
    scenes = sorted(p.relative_to(ASSETS).as_posix() for p in (ASSETS / "scenes").glob("*.json"))
    raise NearError(f"scene '{name}' not found; scenes in assets/: {', '.join(scenes) or 'none'}")


def resolve_document(name: str) -> Path:
    """Accepts a path, or a name under assets/ or assets/ui/."""
    for candidate in (ASSETS / name, ASSETS / "ui" / name, Path(name)):
        if candidate.is_file() and candidate.resolve().is_relative_to(ASSETS):
            return candidate.resolve()
    documents = sorted(p.relative_to(ASSETS).as_posix() for p in (ASSETS / "ui").rglob("*.rml"))
    raise NearError(f"document '{name}' not found; documents in assets/: {', '.join(documents) or 'none'}")


def report_or_path(name: str) -> Path:
    """`last` is the newest report made with F8 or by a crash."""
    if name != "last":
        return Path(name)
    reports = [path for path in (NEAR_DIR / "reports").glob("*") if path.is_dir()]
    if not reports:
        raise NearError("no report in .near/reports/ yet; press F8 while playing (near run)")
    return max(reports, key=lambda path: path.stat().st_mtime)


def resolve_state(name: str) -> tuple[Path, str | None]:
    """A state file, or a report folder. Also returns the scene the report was about."""
    path = report_or_path(name)
    scene = None
    if path.is_dir():
        info = path / "info.json"
        if info.is_file():
            scene = json.loads(info.read_text(encoding="utf-8")).get("scene")
        path = path / "now.state"
    if not path.is_file():
        raise NearError(f"state '{name}' not found; give a file from near sim --save-state or a report folder "
                        "made with F8 (a crash leaves no state, only the replay)")
    return path.resolve(), scene


def run_headless(preset: str, arguments: list[str], log_name: str, timeout: float) -> tuple[Result | None, str]:
    """Builds and runs near_headless. Returns (failure, stdout); failure is None on success."""
    env = build.environment()
    built = build.build_preset(preset, env)
    if not built.ok:
        return built, ""
    log = new_log(log_name)
    # From the repository root, so the scene paths written into replays are relative to it.
    result = run([str(app_exe("near_headless", preset)), *arguments], env=env, log=log, timeout=timeout, cwd=ROOT)
    if result.timed_out:
        return Result(False, f"near_headless timed out after {result.seconds:.0f} s", log=log), result.output
    if not result.ok:
        lines = [line for line in result.output.strip().splitlines() if line.strip()]
        return Result(False, f"near_headless failed with code {result.code}", lines[-30:], log=log), result.output
    return None, result.output


def run_cooker(preset: str, env: dict, log: Path, force: bool = False) -> tuple[list[str], list[str]]:
    """Cooks what changed, with near_cooker already built. Returns (problems, every line it wrote)."""
    result = run([str(app_exe("near_cooker", preset)), "--assets", rel(ASSETS), "--output", rel(COOKED),
                  *(["--force"] if force else [])], env=env, log=log, timeout=600, cwd=ROOT)
    lines = [line for line in result.output.strip().splitlines() if line.strip()]
    if result.ok:
        return [], lines
    problems = [line.removeprefix("error: ") for line in lines if line.startswith("error: ")]
    return problems or [f"near_cooker failed with code {result.code}", *lines[-30:]], lines


def cook_assets(preset: str, env: dict, log: Path, force: bool = False) -> tuple[list[str], str]:
    """The same, but returns (problems, its last line)."""
    problems, lines = run_cooker(preset, env, log, force)
    return problems, "" if problems else lines[-1]


def cook(args) -> Result:
    """near cook: what run, shot, bench and check do first, by itself."""
    env = build.environment()
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    log = new_log("cook")
    problems, summary = cook_assets(args.preset, env, log, args.force)
    if problems:
        return Result(False, "some assets could not be cooked; the others were", problems, log=log)
    return Result(True, f"{rel(COOKED)}: {summary}", log=log)


def _cook_failure(problems: list[str], log: Path) -> Result:
    return Result(False, "the assets could not be cooked", problems, log=log)


def shot(args) -> Result:
    """near shot: one picture of a scene, or of a document of the interface, without a window."""
    document = args.scene.endswith(".rml")
    scene = resolve_document(args.scene) if document else resolve_scene(args.scene)
    env = build.environment()
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    output = Path(args.output).resolve() if args.output else OUT_DIR / "shot" / f"{scene.stem}.png"
    log = new_log("shot")
    problems, _ = cook_assets(args.preset, env, log)
    if problems:
        return _cook_failure(problems, log)
    result = run([str(app_exe("near_shot", args.preset)), "--output", str(output),
                  *(["--document", scene.relative_to(ASSETS).as_posix()] if document else ["--scene", rel(scene)]),
                  *(["--data", args.data] if args.data else []),
                  "--tick", str(args.tick), "--size", args.size, "--cache", rel(NEAR_DIR / "cache"),
                  *(["--camera", args.camera] if args.camera else []),
                  *(["--players", str(args.players)] if args.players else []),
                  *(["--load-state", str(resolve_state(args.load_state)[0])] if args.load_state else []),
                  *(["--bots"] if args.bots else []),
                  *(["--physics"] if args.physics else []),
                  *(["--nav"] if args.nav else [])],
                 env=env, log=log, timeout=args.timeout, cwd=ROOT)
    if result.timed_out:
        return Result(False, f"near_shot timed out after {result.seconds:.0f} s", log=log)
    if not result.ok:
        lines = [line for line in result.output.strip().splitlines() if line.strip()]
        return Result(False, f"near_shot failed with code {result.code}", lines[-30:], log=log)
    return Result(True, f"{rel(scene)}: {_last_line(result.output)}", [f"picture: {rel(output)}"],
                  {"scene": rel(scene), "picture": rel(output), "tick": args.tick})


def listen(args) -> Result:
    """near listen: for sound what near shot is for pictures."""
    played = args.scene == "last" or Path(args.scene).is_dir() or args.scene.endswith(".replay")
    source = resolve_replay(args.scene) if played else resolve_scene(args.scene)
    name = source.parent.name if source.name == "input.replay" else source.stem
    env = build.environment()
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    output = Path(args.output).resolve() if args.output else OUT_DIR / "listen" / f"{name}.wav"
    log = new_log("listen")
    problems, _ = cook_assets(args.preset, env, log)
    if problems:
        return _cook_failure(problems, log)
    result = run([str(app_exe("near_listen", args.preset)), "--replay" if played else "--scene", rel(source),
                  "--output", str(output),
                  *(["--ticks", str(args.ticks)] if args.ticks is not None else []),
                  *(["--bots", str(args.bots)] if args.bots else []),
                  *(["--load-state", str(resolve_state(args.load_state)[0])] if args.load_state else [])],
                 env=env, log=log, timeout=args.timeout, cwd=ROOT)
    if result.timed_out:
        return Result(False, f"near_listen timed out after {result.seconds:.0f} s", log=log)
    lines = [line for line in result.output.strip().splitlines() if line.strip()]
    if not result.ok:
        return Result(False, f"near_listen failed with code {result.code}", lines[-30:], log=log)
    sounds = [line for line in lines if line.startswith("tick ") and "volume" in line]
    text = output.with_suffix(".txt")
    text.write_text("".join(f"{line}\n" for line in sounds), encoding="utf-8", newline="\n")
    shown = sounds[:30] + ([f"... and {len(sounds) - 30} more"] if len(sounds) > 30 else [])
    return Result(True, f"{rel(source)}: {_last_line(result.output)}",
                  [*shown, f"sound: {rel(output)}", f"list: {rel(text)}"],
                  {"source": rel(source), "sound": rel(output), "list": rel(text), "count": len(sounds)})


def _last_line(output: str) -> str:
    lines = [line for line in output.strip().splitlines() if line.strip()]
    return lines[-1] if lines else "no output"


def sim(args) -> Result:
    scene = resolve_scene(args.scene)
    dump = Path(args.dump).resolve() if args.dump else OUT_DIR / "sim" / f"{scene.stem}.json"
    arguments = ["--scene", rel(scene), "--ticks", str(args.ticks), "--seed", str(args.seed), "--dump", str(dump),
                 "--bots", str(args.bots)]
    details = [f"dump: {rel(dump)}"]
    if args.record:
        record = Path(args.record).resolve()
        arguments += ["--record", str(record)]
        details.append(f"replay: {rel(record)}")
    if args.threads is not None:
        arguments += ["--threads", str(args.threads)]
    if args.load_state:
        arguments += ["--load-state", str(resolve_state(args.load_state)[0])]
    if args.save_state:
        state = Path(args.save_state).resolve()
        arguments += ["--save-state", str(state)]
        details.append(f"state: {rel(state)}")
    if args.dump_events:
        events = Path(args.dump_events).resolve()
        arguments += ["--dump-events", str(events)]
        details.append(f"events: {rel(events)}")
    failure, output = run_headless(args.preset, arguments, "sim", args.timeout)
    if failure:
        return failure
    return Result(True, f"{rel(scene)}: {_last_line(output)}", details,
                  {"scene": rel(scene), "dump": rel(dump), "ticks": args.ticks})


# What a person would press, from the title to a match with somebody else's machine. The host has a robot,
# because nobody moves the two people.
HOST_KEYS = ("title:down,title:enter,network:enter,"
             "lobby:down,lobby:right,lobby:up,lobby:enter")
GUEST_KEYS = ("title:down,title:enter,network:up,network:up,network:enter,"
              + "".join("address:left," for _ in range(9))
              + "".join(f"address:digit{digit}," for digit in "127000000001") + "address:enter")


def _net_processes(args, scene: Path) -> Result:
    """The game as people open it, twice and without a screen: both must see the same match end. First with a
    game opened by the options, and then through the menus."""
    env = build.environment()
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    log = new_log("net")
    problems, _ = cook_assets(args.preset, env, log)
    if problems:
        return _cook_failure(problems, log)
    data = json.loads(scene.read_text(encoding="utf-8"))
    for entity in data["entities"].values():
        if "match" in entity:
            entity["match"].update({"points_to_win": 5, "countdown_s": 1})
    short = OUT_DIR / "net" / "short_match.json"
    short.parent.mkdir(parents=True, exist_ok=True)
    short.write_text(json.dumps(data), encoding="utf-8")
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as probe:
        probe.bind(("127.0.0.1", 0))
        address = f"127.0.0.1:{probe.getsockname()[1]}"
    base = [str(app_exe("near_game", args.preset)), "--scene", rel(short), "--video-driver", "offscreen",
            "--no-render", "--mute", "--matches", "1"]
    timeout = min(args.timeout, 120)
    lines = []
    for way, host_args, guest_args in (
            ("by the options", ["--bots", "1", "--host", address], ["--bots", "1", "--join", address]),
            ("by the menus", ["--lan", "127.0.0.1", "--press", HOST_KEYS], ["--press", GUEST_KEYS])):
        result = _two_processes([*base, *host_args], [*base, *guest_args], env, log, timeout)
        lines += [f"{way}, {line}" for line in result.details]
        if not result.ok:
            return Result(False, f"{way}: {result.summary}", result.details, log=log)
    return Result(True, f"{rel(scene)}: two processes, the same match, by the options and by the menus", lines, log=log)


def _two_processes(host_command: list[str], guest_command: list[str], env: dict, log: Path, timeout: float) -> Result:
    with ThreadPoolExecutor() as pool:
        host = pool.submit(run, host_command, env=env, log=log, timeout=timeout, cwd=ROOT)
        time.sleep(1)
        guest = run(guest_command, env=env, log=new_log("net-guest"), timeout=timeout, cwd=ROOT)
        host = host.result()
    results = {}
    for name, result in (("host", host), ("guest", guest)):
        lines = [line for line in result.output.splitlines() if line.strip()]
        if not result.ok:
            why = "timed out" if result.timed_out else f"failed with code {result.code}"
            return Result(False, f"the {name} {why}", lines[-20:], log=log)
        results[name] = [line for line in lines if line.startswith("match ")]
    lines = [f"{name}: {', '.join(found) or 'no match ended'}" for name, found in results.items()]
    same = results["host"] and results["host"] == results["guest"]
    return Result(bool(same), "the same match" if same else "the two do not agree", lines, log=log)


def net(args) -> Result:
    if args.find:
        failure, output = run_headless(args.preset, ["--find", "2"], "net", args.timeout)
        if failure:
            return failure
        games = [line for line in output.strip().splitlines() if line.startswith("game ")]
        return Result(True, _last_line(output), games, {"games": games})
    scene = resolve_scene(args.scene)
    if args.processes:
        return _net_processes(args, scene)
    arguments = ["--scene", rel(scene), "--net", str(args.clients), "--ticks", str(args.ticks), "--seed", str(args.seed),
                 "--bots", str(args.bots), "--delay", str(args.delay), "--jitter", str(args.jitter),
                 "--loss", str(args.loss)]
    failure, output = run_headless(args.preset, arguments, "net", args.timeout)
    if failure:
        return failure
    lines = [line for line in output.strip().splitlines() if line.startswith(("client ", "host: ", "  "))]
    return Result(True, f"{rel(scene)}: {_last_line(output)}", lines, {"scene": rel(scene), "clients": lines})


def resolve_replay(name: str) -> Path:
    """A replay file, or a report folder."""
    path = report_or_path(name).resolve()
    if path.is_dir():
        path = path / "input.replay"
    if not path.is_file():
        raise NearError(f"replay '{name}' not found")
    return path


def replay(args) -> Result:
    path = resolve_replay(args.file)
    name = path.parent.name if path.name == "input.replay" else path.stem
    dump = Path(args.dump).resolve() if args.dump else OUT_DIR / "replay" / f"{name}.json"
    arguments = ["--replay", str(path), "--dump", str(dump)]
    if args.verify:
        arguments.append("--verify")
    if args.ticks is not None:
        arguments += ["--ticks", str(args.ticks)]
    if args.threads is not None:
        arguments += ["--threads", str(args.threads)]
    failure, output = run_headless(args.preset, arguments, "replay", args.timeout)
    if failure:
        if args.verify and "diverged at tick" in output:
            failure.details.append("to see what differs: run the replay with --ticks N on both versions, "
                                   "then near diff-state on the two dumps")
        return failure
    return Result(True, f"{rel(path)}: {_last_line(output)}", [f"dump: {rel(dump)}"], {"dump": rel(dump)})


def run_game(args) -> Result:
    """near run: opens the game. Without --frames it runs until the window closes, with no time limit."""
    state, state_scene = resolve_state(args.load_state) if args.load_state else (None, None)
    scene = resolve_scene(args.scene or state_scene or "arena")
    env = build.environment()
    log = new_log("run")
    from . import watch  # which uses this module
    watcher = watch.Watcher(args.preset, env, log)  # before building, so what changes meanwhile is seen
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    arguments = ["--scene", rel(scene), "--size", args.size, *game_folders(), "--bots", str(args.bots)]
    if args.play:
        arguments.append("--play")
    if args.host:
        arguments += ["--host", args.host]
    if args.join:
        arguments += ["--join", args.join]
    if state:
        arguments += ["--load-state", str(state)]
    if args.report:
        arguments.append("--report")
    if args.frames is not None:
        arguments += ["--frames", str(args.frames)]
    if args.video_driver:
        arguments += ["--video-driver", args.video_driver]
    if args.no_render:
        arguments.append("--no-render")
    if args.mute:
        arguments.append("--mute")
    if args.debug:
        arguments.append("--debug")
    if args.profile:
        arguments.append("--profile")
    if args.fps is not None:
        arguments += ["--fps", str(args.fps)]
    problems, _ = cook_assets(args.preset, env, log)
    if problems:
        return _cook_failure(problems, log)
    arguments += watch.argument(watcher)
    timeout = args.timeout if args.frames is not None else None
    env = {**env, **report_environment(args.preset)}
    with watcher:
        result = run([str(app_exe("near_game", args.preset)), *arguments], env=env, log=log, timeout=timeout,
                     cwd=ROOT)
    lines = [line for line in result.output.strip().splitlines() if line.strip()]
    reports = [line for line in lines if line.startswith("report: ")]
    if result.timed_out:
        return Result(False, f"near_game timed out after {result.seconds:.0f} s", log=log)
    if not result.ok:
        return Result(False, f"near_game failed with code {result.code}", lines[-30:], log=log)
    return Result(True, f"{rel(scene)}: {_last_line(result.output)}", reports,
                  {"reports": [line.removeprefix("report: ") for line in reports]}, log=log)


def game_folders() -> list[str]:
    """Where near_game keeps what it writes, whoever opens it."""
    return ["--cache", rel(NEAR_DIR / "cache"), "--reports", rel(NEAR_DIR / "reports"),
            "--settings", rel(NEAR_DIR / "settings.json")]


def report_environment(preset: str) -> dict[str, str]:
    return {"NEAR_COMMIT": _commit(), "NEAR_PRESET": preset}


def _commit() -> str:
    """What the sources are now, with -dirty when something is not committed."""
    try:
        done = subprocess.run(["git", "describe", "--always", "--dirty", "--exclude=*"], cwd=ROOT,
                              capture_output=True, text=True, timeout=20, check=False)
    except (OSError, subprocess.TimeoutExpired):
        return ""
    return done.stdout.strip()
