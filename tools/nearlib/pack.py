"""near pack: the game in one folder and in one .zip, for machines without this repository."""

from __future__ import annotations

import os
import shutil
import zipfile
from pathlib import Path

from . import build, sim
from .common import IS_WINDOWS, OUT_DIR, ROOT, NearError, Result, new_log, rel, run
from .toolchain import find_tool

NAME = "Coroa"
PRESET = "ship"
FOLDER = OUT_DIR / "pack" / NAME
# Only of the tests and of the tools: no part of them goes along.
NOT_INSIDE = ("basisu", "cmake", "doctest", "shader-slang", "slang", "spirv", "vcpkg", "vulkan-validationlayers")

LAUNCHER = """@echo off
cd /d "%~dp0"
near_game.exe --cache cache --settings settings.json --reports relatos
if errorlevel 1 pause
"""

README = """COROA

Abra Coroa.cmd. Precisa de Windows 10 ou 11 e de placa de vídeo com Vulkan 1.3.

Para jogar em rede, todos precisam da mesma cópia do jogo e estar na mesma rede.

1. Uma pessoa escolhe "Jogar em rede" e "Criar partida". Na primeira vez, o Windows
   pergunta se o jogo pode usar a rede: ela precisa permitir.
2. As outras escolhem "Jogar em rede". A partida aparece na lista. Se não aparecer, use
   "Entrar por endereço", com o endereço que está na tela de quem criou.
3. Quem criou a partida escolhe "Começar".

Mais de uma pessoa pode jogar no mesmo computador, cada uma com um controle.
Se quem criou a partida sair, ela acaba para todos.

F8 grava em "relatos" o que é preciso para ver um problema de novo.
Os créditos estão em assets\\CREDITS.md, e as licenças, em LICENSES.txt.
"""


def _runtime(program: Path, env: dict, log: Path) -> list[Path]:
    """The libraries of the compiler that the program asks for, and those that they ask for. Beside it, nothing
    has to be installed. Running it here would not show that one is missing: Windows has its own copies."""
    root = Path(env.get("VCTOOLSREDISTDIR") or "")
    known = {file.name.lower(): file for file in root.glob("x64/Microsoft.VC*.CRT/*.dll")}
    if not known:
        raise NearError("the libraries of the compiler were not found; see: python tools/near.py doctor")
    dumpbin = find_tool("dumpbin", env)
    if dumpbin is None:
        raise NearError("dumpbin was not found; see: python tools/near.py doctor")
    needed: dict[str, Path] = {}
    left = [program]
    while left:
        listed = run([dumpbin, "/nologo", "/dependents", str(left.pop())], env=env, log=log, timeout=60)
        if not listed.ok:
            raise NearError(f"dumpbin failed with code {listed.code}; see {rel(log)}")
        for line in listed.output.splitlines():
            name = line.strip().lower()
            if name in known and name not in needed:
                needed[name] = known[name]
                left.append(known[name])
    return sorted(needed.values())


def _licenses() -> str:
    """Of the engine, which asks to go with every copy, and of the libraries inside the game."""
    share = ROOT / ".near" / "deps" / "x64-windows-near" / "x64-windows-near" / "share"
    files = [("NEAR", ROOT / "LICENSE")]
    files += [(file.parent.name, file) for file in sorted(share.glob("*/copyright"))
              if not file.parent.name.startswith(NOT_INSIDE)]
    line = "=" * 80
    return "\n".join(f"{line}\n{name}\n{line}\n\n{file.read_text(encoding='utf-8', errors='replace').strip()}\n"
                     for name, file in files)


def pack(args) -> Result:
    if not IS_WINDOWS:
        return Result(False, "near pack only makes the folder for Windows, on Windows")
    env = build.environment()
    built = build.build_preset(PRESET, env)
    if not built.ok:
        return built
    log = new_log("pack")
    problems, _ = sim.cook_assets(PRESET, env, log)
    if problems:
        return Result(False, "the assets could not be cooked", problems, log=log)
    program = sim.app_exe("near_game", PRESET)
    runtime = _runtime(program, env, log)

    if FOLDER.exists():
        shutil.rmtree(FOLDER)  # of the last time
    FOLDER.mkdir(parents=True)
    for file in (program, *runtime):
        shutil.copy2(file, FOLDER)
    shutil.copytree(ROOT / "assets", FOLDER / "assets", ignore=shutil.ignore_patterns("_source"))
    shutil.copytree(sim.COOKED, FOLDER / ".near" / "cooked")
    (FOLDER / f"{NAME}.cmd").write_text(LAUNCHER, encoding="ascii", newline="\r\n")
    (FOLDER / "LEIA-ME.txt").write_text(README, encoding="utf-8-sig", newline="\r\n")
    (FOLDER / "LICENSES.txt").write_text(_licenses(), encoding="utf-8", newline="\r\n")

    # As on another machine: from its own folder, and without what this one has in the PATH.
    alone = {name: value for name, value in os.environ.items() if name.upper() in ("SYSTEMROOT", "TEMP", "TMP")}
    tried = run([str(FOLDER / "near_game.exe"), "--video-driver", "offscreen", "--no-render", "--mute",
                 "--play", "--bots", "2", "--frames", "120"], env=alone, cwd=FOLDER, log=log, timeout=60)
    if not tried.ok:
        return Result(False, "the packed game does not run", tried.output.splitlines()[-10:], log=log)

    file = FOLDER.with_suffix(".zip")
    with zipfile.ZipFile(file, "w", zipfile.ZIP_DEFLATED) as out:
        for path in sorted(FOLDER.rglob("*")):
            if path.is_file():
                out.write(path, Path(NAME) / path.relative_to(FOLDER))
    size = file.stat().st_size / 1e6
    return Result(True, f"{rel(file)}: {size:.0f} MB, for any PC with Windows and Vulkan 1.3",
                  data={"file": rel(file), "folder": rel(FOLDER)}, log=log)
