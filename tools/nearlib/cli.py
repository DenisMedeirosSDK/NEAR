"""Argument parsing and command dispatch."""

from __future__ import annotations

import argparse

from .common import NearError, Result, setup_stdio
from .doctor import doctor


def build_parser() -> argparse.ArgumentParser:
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument("--json", action="store_true", help="structured output")

    parser = argparse.ArgumentParser(prog="near", description="NEAR engine command line")
    commands = parser.add_subparsers(dest="command", required=True)

    p = commands.add_parser("doctor", parents=[common], help="check that this machine can build the project")
    p.set_defaults(run=doctor)
    return parser


def main(argv: list[str] | None = None) -> int:
    setup_stdio()
    args = build_parser().parse_args(argv)
    try:
        result = args.run(args)
    except NearError as error:
        result = Result(False, str(error))
    return result.emit(args.command, args.json)
