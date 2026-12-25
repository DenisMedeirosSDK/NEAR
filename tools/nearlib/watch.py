"""Hot reload: watches assets/ and the shaders while the game is open.

What changed is cooked or compiled here, because the game has neither the importers nor the compiler, and told to the
game in a file that only grows (game/present/changes.h).
"""

from __future__ import annotations

import re
import shlex
import shutil
import sys
import threading
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

from .build import build_dir, parse_errors
from .common import IS_WINDOWS, NEAR_DIR, ROOT, rel, run
from .sim import ASSETS, run_cooker

SHADERS = ROOT / "engine" / "render" / "shaders"
FOLDER = NEAR_DIR / "watch"
SECONDS = 0.2
# The game reads these as they are; near_cooker makes the others.
AS_THEY_ARE = {".json", ".rml", ".rcss"}


def slangc_command(ninja_command: str, output: Path, windows: bool = IS_WINDOWS) -> list[str]:
    """The command of cmake/NearShaders.cmake as ninja runs it, but writing plain SPIR-V to `output`."""
    found = re.search(r"\S*slangc(?:\.exe)?\"? .*? -o \S+", ninja_command)
    if not found:
        raise ValueError(f"no slangc in: {ninja_command}")
    words = [word.strip('"') for word in shlex.split(found[0], posix=not windows)]
    for option in ("-source-embed-style", "-source-embed-name", "-depfile", "-o"):
        if option in words:
            at = words.index(option)
            del words[at:at + 2]
    return [*words, "-o", str(output)]


class Watcher:
    """with Watcher(...): the files are looked at from time to time by a thread."""

    def __init__(self, preset: str, env: dict, log: Path, folder: Path = FOLDER, assets: Path = ASSETS,
                 shaders: Path = SHADERS):
        self.preset, self.env, self.log = preset, env, log
        self.folder, self.assets, self.shaders = folder, assets, shaders
        self.file = folder / "changes.txt"
        self.handled = self.last = self.snapshot()
        self.asset_problems: list[str] = []
        self.shader_problems: list[str] = []
        self.told: list[str] = []
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._loop, name="watch", daemon=True)

    def __enter__(self) -> Watcher:
        shutil.rmtree(self.folder, ignore_errors=True)
        self.folder.mkdir(parents=True)
        self.file.write_text("", encoding="utf-8")
        self._thread.start()
        return self

    def __exit__(self, *_) -> None:
        self._stop.set()
        self._thread.join()

    def _loop(self) -> None:
        while not self._stop.wait(SECONDS):
            try:
                self.step()
            except Exception as error:  # noqa: BLE001: the game goes on, and says why it no longer reloads
                self.tell([f"problem hot reload: {error}"])

    def snapshot(self) -> dict[Path, tuple[int, int]]:
        files = {}
        for folder, kinds in ((self.assets, None), (self.shaders, {".slang"})):
            for path in folder.rglob("*"):
                inside = path.relative_to(folder).parts
                if (kinds and path.suffix not in kinds) or inside[0].startswith("_"):
                    continue
                try:
                    stat = path.stat()
                except FileNotFoundError:
                    continue  # removed meanwhile
                if path.is_file():
                    files[path] = (stat.st_mtime_ns, stat.st_size)
        return files

    def step(self) -> None:
        """Looks once. A change counts when two looks in a row see the same, so files half written are not read."""
        now = self.snapshot()
        settled = now == self.last
        self.last = now
        if not settled or now == self.handled:
            return
        changed = sorted(p for p in now.keys() | self.handled.keys() if now.get(p) != self.handled.get(p))
        self.handled = now
        self.handle(changed)

    def handle(self, changed: list[Path]) -> None:
        lines: list[str] = []
        assets = [p for p in changed if p.is_relative_to(self.assets)]
        # Textures first: a material changed together with them may need them.
        if any(p.suffix not in AS_THEY_ARE for p in assets):
            self.asset_problems, output = run_cooker(self.preset, self.env, self.log)
            lines += [f"changed {line.removeprefix('cooked ')}" for line in output if line.startswith("cooked ")]
        lines += [f"changed {p.relative_to(self.assets).as_posix()}" for p in assets
                  if p.suffix in AS_THEY_ARE]
        slang = {p.stem for p in changed if p.is_relative_to(self.shaders)}
        if slang:
            lines += self.compile_shaders(slang)
        problems = [" ".join(p.split()) for p in self.asset_problems + self.shader_problems]
        if problems != self.told:
            lines += ["clear", *(f"problem {p}" for p in problems)]
            self.told = problems
        self.tell(lines)

    def compile_shaders(self, changed: set[str]) -> list[str]:
        build = build_dir(self.preset)
        embedded = "engine/render/shaders/{}.spv.h"
        names = [p.stem for p in sorted(self.shaders.glob("*.slang")) if (build / embedded.format(p.stem)).exists()]
        # A file that is only included may be in any of them.
        wanted = [n for n in names if n in changed] if changed <= set(names) else names

        def compile_one(name: str) -> list[str]:
            asked = run(["ninja", "-C", str(build), "-t", "commands", "-s", embedded.format(name)], env=self.env,
                        log=self.log, timeout=60)
            if not asked.ok:
                return [f"{name}.slang: ninja does not know how to compile it"]
            part = self.folder / f"{name}.part.spv"
            result = run(slangc_command(asked.output, part), env=self.env, log=self.log, timeout=60)
            if not result.ok:
                return parse_errors(result.output) or [f"{name}.slang: slangc failed with code {result.code}"]
            part.replace(self.folder / f"{name}.spv")
            return []

        with ThreadPoolExecutor() as pool:
            failures = dict(zip(wanted, pool.map(compile_one, wanted)))
        self.shader_problems = list(dict.fromkeys(line for lines in failures.values() for line in lines))
        return [f"shader {name}" for name, lines in failures.items() if not lines]

    def tell(self, lines: list[str]) -> None:
        with self.file.open("a", encoding="utf-8", newline="\n") as file:
            file.write("".join(f"{line}\n" for line in lines))
        for line in lines:
            if line != "clear":
                print(f"reload: {line}", file=sys.stderr, flush=True)


def argument(watcher: Watcher) -> list[str]:
    return ["--watch", rel(watcher.file)]
