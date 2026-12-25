"""Argument parsing and command dispatch."""

from __future__ import annotations

import argparse

from . import bench, build, check, diff, edit, move, pack, sim
from .common import NearError, Result, setup_stdio
from .doctor import doctor


def build_parser() -> argparse.ArgumentParser:
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--json", action="store_true", help="structured output")

    parser = argparse.ArgumentParser(prog="near", description="NEAR engine command line")
    commands = parser.add_subparsers(dest="command", required=True)

    p = commands.add_parser("doctor", parents=[common], help="check that this machine can build the project")
    p.set_defaults(run=doctor)

    presets = build.preset_names()

    p = commands.add_parser("setup", parents=[common], help="fetch the pinned vcpkg and configure presets")
    p.add_argument("--preset", action="append", choices=presets, help="repeatable, default dev")
    p.set_defaults(run=build.setup)

    p = commands.add_parser("build", parents=[common], help="compile, printing only errors")
    p.add_argument("--preset", default="dev", choices=presets)
    p.set_defaults(run=build.build)

    p = commands.add_parser("test", parents=[common], help="build and run the tests")
    p.add_argument("filter", nargs="?", default="", help="substring of the test name")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300)
    p.set_defaults(run=build.test)

    p = commands.add_parser("check", parents=[common], help="formatting, clang-tidy, architecture rules, assets")
    p.add_argument("--fix", action="store_true", help="rewrite code and asset files into canonical form")
    p.add_argument("--no-format", action="store_true")
    p.add_argument("--no-tidy", action="store_true", help="skip clang-tidy, the slowest part")
    p.add_argument("--no-assets", action="store_true", help="skip loading the scenes and prefabs in assets/")
    p.set_defaults(run=check.check)

    p = commands.add_parser("cook", parents=[common], help="turn the assets that changed into what the game reads")
    p.add_argument("--force", action="store_true", help="also what did not change")
    p.add_argument("--preset", default="dev", choices=presets)
    p.set_defaults(run=sim.cook)

    p = commands.add_parser("pack", parents=[common], help="put the game in a .zip, for machines without this repository")
    p.set_defaults(run=pack.pack)

    p = commands.add_parser("mv", parents=[common], help="move an asset, or a folder of them, and correct who names it")
    p.add_argument("source", help="as in models/crate.glb, with or without assets/")
    p.add_argument("target", help="new path, or an existing folder; the kind of asset stays the same")
    p.add_argument("--preset", default="dev", choices=presets)
    p.set_defaults(run=move.move_asset)

    p = commands.add_parser("sim", parents=[common], help="simulate a scene without window and dump the state")
    p.add_argument("scene", help="path, or name under assets/scenes/")
    p.add_argument("--ticks", type=int, default=600, help="60 per second (default 600)")
    p.add_argument("--seed", type=int, default=1)
    p.add_argument("--dump", help="JSON with the final state (default .near/out/sim/<scene>.json)")
    p.add_argument("--bots", type=int, default=0, help="players who play by themselves in slots 0..K-1")
    p.add_argument("--record", help="write a replay with the commands and hashes of every tick")
    p.add_argument("--load-state", help="start from a state file or report folder instead of the scene as loaded")
    p.add_argument("--save-state", help="write the final state, for --load-state")
    p.add_argument("--dump-events", help="write every event of every tick as JSON lines")
    p.add_argument("--threads", type=int, help="worker threads besides the main one; the result is the same")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300)
    p.set_defaults(run=sim.sim)

    p = commands.add_parser("net", parents=[common], help="play a scene with bots on a host and its clients, on a network "
                                                         "in memory, and say what each client got")
    p.add_argument("scene", nargs="?", default="arena", help="path, or name under assets/scenes/ (default arena)")
    p.add_argument("--find", action="store_true", help="instead, list the games that others host on the local network")
    p.add_argument("--clients", type=int, default=1, help="machines besides the host, with a player each (default 1)")
    p.add_argument("--bots", type=int, default=1, help="players on the host (default 1)")
    p.add_argument("--delay", type=int, default=0, help="milliseconds that a message takes, one way (default 0)")
    p.add_argument("--jitter", type=int, default=0, help="up to this many milliseconds more (default 0)")
    p.add_argument("--loss", type=int, default=0, help="percentage of messages that do not arrive (default 0)")
    p.add_argument("--ticks", type=int, default=1800, help="60 per second (default 1800)")
    p.add_argument("--seed", type=int, default=1, help="of the game and of the network; the same one repeats everything")
    p.add_argument("--processes", action="store_true",
                   help="instead, the game itself twice, a host and a guest, through the system's network, until a short match ends")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300)
    p.set_defaults(run=sim.net)

    p = commands.add_parser("run", parents=[common], help="open the game in a window")
    p.add_argument("scene", nargs="?", help="path, or name under assets/scenes/ (default arena)")
    p.add_argument("--size", default="1280x720", help="window size, WIDTHxHEIGHT (default 1280x720)")
    p.add_argument("--frames", type=int, help="quit after N frames (default: when the window closes)")
    p.add_argument("--video-driver", help="SDL video driver; offscreen needs no display")
    p.add_argument("--bots", type=int, default=0, help="players who play by themselves, in the last K of the 4 slots")
    p.add_argument("--play", action="store_true", help="straight to the match, without the menu before it")
    p.add_argument("--host", nargs="?", const="47600", metavar="[ADDRESS:]PORT",
                   help="let others join from their machines (default port 47600)")
    p.add_argument("--join", metavar="ADDRESS[:PORT]", help="play in the game that another machine hosts")
    p.add_argument("--load-state", help="continue from a state file, or from the moment of a report: its folder, or last")
    p.add_argument("--report", action="store_true", help="write a report at the end, as F8 does while playing")
    p.add_argument("--fps", type=int, help="frames per second at most (default: the display's refresh rate)")
    p.add_argument("--debug", action="store_true", help="start with the debug panel (F1) open")
    p.add_argument("--profile", action="store_true", help="let Tracy connect: CPU zones and GPU time per pass")
    p.add_argument("--mute", action="store_true", help="no sound")
    p.add_argument("--no-render", action="store_true", help="do not draw; for machines without a GPU")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300, help="only with --frames")
    p.set_defaults(run=sim.run_game)

    p = commands.add_parser("edit", parents=[common], help="open a scene in the editor")
    p.add_argument("scene", nargs="?", default="arena", help="path, or name under assets/scenes/ (default arena)")
    p.add_argument("--select", metavar="ENTITY", help="start with it selected, and look at it")
    p.add_argument("--shot", nargs="?", const="", metavar="F.png",
                   help="write a picture of the editor and leave, without a window (default .near/out/edit/<scene>.png)")
    p.add_argument("--size", default="1600x900", help="window or picture size, WIDTHxHEIGHT (default 1600x900)")
    p.add_argument("--frames", type=int, help="quit after N frames (default: when the window closes)")
    p.add_argument("--video-driver", help="SDL video driver; offscreen needs no display")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300, help="only with --frames or --shot")
    p.set_defaults(run=edit.edit)

    p = commands.add_parser("shot", parents=[common], help="write a picture of a scene or of a document (.rml), without a window")
    p.add_argument("scene", help="path, or name under assets/scenes/; ui/sample.rml for a document")
    p.add_argument("--data", help="JSON with what the document shows (default: the .json next to it)")
    p.add_argument("-o", "--output", help="PNG to write (default .near/out/shot/<scene>.png)")
    p.add_argument("--tick", type=int, default=0, help="ticks to simulate first, 60 per second (default 0)")
    p.add_argument("--camera", help="entity with a viewpoint, or X,Y,Z:X,Y,Z for a position and what it looks at; "
                                    "when it starts with a minus, write --camera=-1,2,3:0,0,0")
    p.add_argument("--players", type=int, help="the screen as K players see it, from slots 0..K-1")
    p.add_argument("--load-state", help="show a state file or report folder instead of the scene as loaded")
    p.add_argument("--bots", action="store_true", help="the players of --players play, and start the match")
    p.add_argument("--physics", action="store_true", help="also draw the colliders, as lines; needs --tick 1 or more")
    p.add_argument("--nav", action="store_true", help="also draw where players can walk; needs --tick 1 or more")
    p.add_argument("--size", default="1280x720", help="picture size, WIDTHxHEIGHT (default 1280x720)")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300)
    p.set_defaults(run=sim.shot)

    p = commands.add_parser("listen", parents=[common], help="write what is heard, as a WAV and as text")
    p.add_argument("scene", help="path or name under assets/scenes/; or a replay, a report folder, or last")
    p.add_argument("-o", "--output", help="WAV to write (default .near/out/listen/<scene>.wav); the text goes beside it")
    p.add_argument("--ticks", type=int, help="60 per second (default 600, or the whole replay)")
    p.add_argument("--bots", type=int, default=0, help="players who play by themselves in slots 0..K-1")
    p.add_argument("--load-state", help="start from a state file or report folder instead of the scene as loaded")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300)
    p.set_defaults(run=sim.listen)

    p = commands.add_parser("replay", parents=[common], help="play a replay or a report; --verify compares the hashes")
    p.add_argument("file", help="replay, folder of a report, or last for the newest report")
    p.add_argument("--verify", action="store_true", help="stop at the first tick whose state hash differs")
    p.add_argument("--ticks", type=int, help="stop after N ticks")
    p.add_argument("--threads", type=int, help="worker threads besides the main one; the result is the same")
    p.add_argument("--dump", help="JSON with the final state (default .near/out/replay/<replay>.json)")
    p.add_argument("--preset", default="dev", choices=presets)
    p.add_argument("--timeout", type=float, default=300)
    p.set_defaults(run=sim.replay)

    p = commands.add_parser("bench", parents=[common], help="measure fixed scenes and compare with this machine's times")
    p.add_argument("names", nargs="*", help=f"which: {', '.join(bench.BENCHES)} (default: all)")
    p.add_argument("--runs", type=int, default=5, help="times to run each; the fastest counts (default 5)")
    p.add_argument("--update", action="store_true", help="keep the times in tests/bench/, to compare with from now on")
    p.add_argument("--slow-us", type=int, default=0, help="waste N microseconds per tick, to prove that it is noticed")
    p.add_argument("--preset", default="ship", choices=presets, help="default ship: no asserts, no validation layers")
    p.add_argument("--timeout", type=float, default=120, help="of each run")
    p.set_defaults(run=bench.bench)

    p = commands.add_parser("diff-state", parents=[common], help="show what differs between two state dumps")
    p.add_argument("a")
    p.add_argument("b")
    p.add_argument("--max", type=int, default=40, help="differences to print (default 40)")
    p.set_defaults(run=diff.diff_state)
    return parser


def main(argv: list[str] | None = None) -> int:
    setup_stdio()
    args = build_parser().parse_args(argv)
    try:
        result = args.run(args)
    except NearError as error:
        result = Result(False, str(error))
    return result.emit(args.command, args.json)
