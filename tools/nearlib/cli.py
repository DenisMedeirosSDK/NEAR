"""Argument parsing and command dispatch."""

from __future__ import annotations

import argparse

from . import build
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
    return parser


def main(argv: list[str] | None = None) -> int:
    setup_stdio()
    args = build_parser().parse_args(argv)
    try:
        result = args.run(args)
    except NearError as error:
        result = Result(False, str(error))
    return result.emit(args.command, args.json)
