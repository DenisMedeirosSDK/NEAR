"""Remembers which files clang-tidy already found clean, so `near check` only lints what changed.

The key of a file covers everything its result depends on: its contents and those of every header it includes (as
recorded by ninja when it was compiled), its compile command, .clang-tidy and the clang-tidy program. Only clean
results are remembered, so a finding is always reported again.
"""

from __future__ import annotations

import hashlib
import json
import os
from pathlib import Path

from .common import NEAR_DIR, ROOT, run

CACHE = NEAR_DIR / "tidy_cache.json"


def parse_deps(text: str) -> dict[str, list[str]]:
    """Output of `ninja -t deps`: object -> files it was built from. Entries out of date are left out."""
    deps: dict[str, list[str]] = {}
    current: list[str] | None = None
    for line in text.splitlines():
        if line.startswith(" "):
            if current is not None:
                current.append(line.strip())
        elif ": #deps " in line:
            name, _, rest = line.partition(": #deps ")
            current = deps.setdefault(name.replace("\\", "/"), []) if rest.endswith("(VALID)") else None
    return deps


class TidyCache:
    def __init__(self, database: Path, tool: Path, env: dict, path: Path = CACHE):
        self._path = path
        self._digests: dict[str, str] = {}
        self._database = database
        try:
            self._clean = set(json.loads(path.read_text(encoding="utf-8")))
        except (OSError, ValueError):
            self._clean = set()
        listing = run(["ninja", "-C", str(database), "-t", "deps"], env=env, timeout=120)
        self._deps = parse_deps(listing.output)
        commands = json.loads((database / "compile_commands.json").read_text(encoding="utf-8"))
        self._units = {Path(c["file"]).resolve(): c for c in commands}
        # ninja leaves system headers out; INCLUDE names their folders, with the toolset's version in them.
        self._common = self._digest(str(tool)) + env.get("INCLUDE", "")
        self._used: set[str] = set()

    def _digest(self, name: str) -> str:
        if name not in self._digests:
            path = Path(os.path.normpath(self._database / name))  # keeps an absolute name as it is
            try:
                if ROOT in path.parents and NEAR_DIR not in path.parents:
                    value = hashlib.sha256(path.read_bytes()).hexdigest()
                else:  # libraries and the toolchain: thousands of files, replaced only by an installation
                    stat = path.stat()
                    value = f"{stat.st_size}:{stat.st_mtime_ns}"
            except OSError:
                value = "missing"
            self._digests[name] = value
        return self._digests[name]

    def key(self, unit: Path) -> str | None:
        """None when ninja does not know the file's headers: then it is always linted."""
        command = self._units.get(unit.resolve())
        # ninja names objects relative to the build folder; the compile database, by their full path.
        output = os.path.relpath(self._database / command["output"], self._database) if command else ""
        deps = self._deps.get(output.replace("\\", "/"))
        if not deps:
            return None
        text = [self._common, command["command"], str(unit), self._digest(str(unit.resolve()))]
        # The nearest .clang-tidy, and those above it, which it may inherit from.
        text += [self._digest(str(folder / ".clang-tidy")) for folder in unit.resolve().parents
                 if folder == ROOT or ROOT in folder.parents]
        text += [f"{name}={self._digest(name)}" for name in sorted(deps)]
        return hashlib.sha256("\n".join(text).encode("utf-8")).hexdigest()

    def is_clean(self, key: str | None) -> bool:
        if key is None or key not in self._clean:
            return False
        self._used.add(key)
        return True

    def add_clean(self, key: str | None) -> None:
        if key is not None:
            self._used.add(key)

    def save(self) -> None:
        self._path.write_text(json.dumps(sorted(self._used)), encoding="utf-8")
