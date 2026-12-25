#!/usr/bin/env python3
"""NEAR command line. Single entry point for every project task.

Contract for all commands: exit code 0 only on success, short summary on stdout,
full log under .near/out/, --json for structured output, never prompts, always has a timeout.
"""

import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from nearlib import python_version  # noqa: E402

# Before the other imports: once they use something newer, an old Python would fail there without saying why.
if python_version.problem():
    sys.exit("near: " + python_version.problem())

from nearlib.cli import main  # noqa: E402

if __name__ == "__main__":
    sys.exit(main())
