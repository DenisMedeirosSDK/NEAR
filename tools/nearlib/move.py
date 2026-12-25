"""near mv: moves an asset, or a folder of them, and corrects who names it."""

from __future__ import annotations

import posixpath
import re
from dataclasses import dataclass, field
from pathlib import Path, PurePosixPath

from . import build, check
from .common import ROOT, NearError, Result, new_log

CODE_DIRS = ("engine", "game", "editor", "apps", "tests")
# Only read: these name assets as examples, or build the path from parts.
READ_DIRS = ("tools", "assets/_source")
CODE_SUFFIXES = {".h", ".cpp", ".py", ".slang"}
CREDITS = "CREDITS.md"
# What the engine or the tools find by a fixed name.
FIXED = ("config", "_source", CREDITS)
_QUOTED = re.compile(r'"([^"\n\\]+)"')
# In a document or a style: href="base.rcss", src="../textures/a.png", and `src: ui/fonts/a.ttf;`.
_LINKED = re.compile(r'(\b(?:href|src)=")([^"\n]+)(")|(\bsrc:\s*)([^;\s]+)(\s*;)')
_BACKTICKED = re.compile(r"`([^`\n]+)`")


@dataclass
class Move:
    """Everything that changes, still to be done. Paths of assets are logical: "models/crate.glb"."""

    files: dict[str, str] = field(default_factory=dict)  # old path of each asset to the new one
    edits: dict[Path, str] = field(default_factory=dict)  # new text of each file that names one
    mentions: list[str] = field(default_factory=list)  # "file:line: text" that a person or an AI should read


def logical(given: str, assets: Path) -> str:
    """The path inside assets/, from what was typed: with or without assets/, and with either slash."""
    path = Path(given.replace("\\", "/"))
    if path.is_absolute():
        try:
            path = path.resolve().relative_to(assets.resolve())
        except ValueError:
            raise NearError(f"{given} is not in {assets.name}/") from None
    parts = path.parts[1:] if path.parts and path.parts[0] == assets.name else path.parts
    if not parts or ".." in parts:
        raise NearError(f"'{given}' does not name an asset; write it as models/crate.glb")
    return "/".join(parts)


def moved_files(assets: Path, source: str, target: str) -> dict[str, str]:
    origin = assets / source
    if not origin.exists():
        folder = origin.parent
        there = sorted(f"{Path(source).parent.as_posix()}/{p.name}" for p in folder.iterdir()) if folder.is_dir() else []
        raise NearError(f"there is no asset '{source}'" + (f"; there are: {', '.join(there[:20])}" if there else ""))
    if origin.is_file() and (assets / target).is_dir():
        target = f"{target.rstrip('/')}/{origin.name}"
    kind = source.split("/")[0]
    if kind in FIXED or source == kind:
        raise NearError(f"'{source}' is found by its name, so it stays where it is")
    if target.split("/")[0] != kind:
        raise NearError(f"what is in {kind}/ must stay in it: the folder says what the file is; got '{target}'")
    if (assets / target).exists():
        raise NearError(f"'{target}' already exists; nothing was moved")
    if origin.is_dir():
        if f"{target}/".startswith(f"{source}/"):
            raise NearError(f"'{target}' is inside '{source}'")
        return {f"{source}/{p.relative_to(origin).as_posix()}": f"{target}/{p.relative_to(origin).as_posix()}"
                for p in sorted(origin.rglob("*")) if p.is_file()}
    if Path(source).suffix != Path(target).suffix:
        raise NearError(f"moving does not convert: '{source}' and '{target}' end differently")
    files = {source: target}
    if source.endswith(".rml") and origin.with_suffix(".json").is_file():
        # The example of what the document shows goes with it.
        files[str(PurePosixPath(source).with_suffix(".json"))] = str(PurePosixPath(target).with_suffix(".json"))
    return files


def corrected_links(text: str, old: str, move: Move) -> str:
    """The links of the document or style that was at `old`: relative to its folder, but for the ones of fonts."""
    here, there = posixpath.dirname(old), posixpath.dirname(move.files.get(old, old))

    def swap(match: re.Match) -> str:
        if match[1]:
            start, link, end = match[1], match[2], match[3]
            named = link[1:] if link.startswith("/") else posixpath.normpath(posixpath.join(here, link))
            if link.startswith("/"):
                return f"{start}/{move.files.get(named, named)}{end}"
            if named not in move.files and here == there:
                return match[0]
            return f"{start}{posixpath.relpath(move.files.get(named, named), there)}{end}"
        return f"{match[4]}{move.files.get(match[5], match[5])}{match[6]}"
    return _LINKED.sub(swap, text)


def plan(root: Path, source: str, target: str) -> Move:
    assets = root / "assets"
    move = Move(files=moved_files(assets, logical(source, assets), logical(target, assets)))

    def corrected(pattern: re.Pattern, text: str) -> str:
        def swap(match: re.Match) -> str:
            quote = match[0][0]
            return f"{quote}{move.files.get(match[1], match[1])}{quote}"
        return pattern.sub(swap, text)

    named = [(path, _QUOTED) for path in sorted(assets.rglob("*.json"))]
    named += [(path, _QUOTED) for folder in CODE_DIRS for path in sorted((root / folder).rglob("*"))
              if path.suffix in CODE_SUFFIXES]
    named.append((assets / CREDITS, _BACKTICKED))
    for path, pattern in named:
        if not path.is_file():
            continue
        text = path.read_bytes().decode("utf-8")
        new = corrected(pattern, text)
        if new != text:
            move.edits[path] = new

    for path in sorted(p for p in assets.rglob("*") if p.suffix in (".rml", ".rcss")):
        text = path.read_bytes().decode("utf-8")
        new = corrected_links(text, path.relative_to(assets).as_posix(), move)
        if new != text:
            move.edits[path] = new

    # What cannot be corrected without understanding it: prose, and code that builds the path from parts.
    whole = re.compile("|".join(rf"(?<![\w/]){re.escape(old)}(?![\w])" for old in move.files))
    # Commands name a scene without the folder and the extension.
    short = [Path(old).name for old in move.files] + [Path(old).stem for old in move.files if old.startswith("scenes/")]
    names = re.compile("|".join(rf'"{re.escape(name)}"' for name in short))
    readable = [path for path, _ in named if path.suffix != ".json"]
    readable += [path for folder in READ_DIRS for path in sorted((root / folder).rglob("*.py"))]
    readable += sorted((root / "docs").glob("*.md")) + sorted(root.glob("*.md"))
    for path in readable:
        if not path.is_file():
            continue
        text = move.edits.get(path) or path.read_bytes().decode("utf-8")
        for number, line in enumerate(text.split("\n"), 1):
            if whole.search(line) or names.search(line):
                move.mentions.append(f"{path.relative_to(root).as_posix()}:{number}: {line.strip()[:120]}")
    return move


def apply(root: Path, move: Move) -> None:
    assets = root / "assets"
    for path, text in move.edits.items():
        path.write_bytes(text.encode("utf-8"))
    for old, new in move.files.items():
        (assets / new).parent.mkdir(parents=True, exist_ok=True)
        (assets / old).rename(assets / new)
    remove_empty_folders(assets, move.files)


def remove_empty_folders(assets: Path, files) -> None:
    """The folders that the files left, up to the one that says the kind of asset."""
    for name in files:
        folder = (assets / name).parent
        while folder.parent != assets and folder.is_dir() and not any(folder.iterdir()):
            folder.rmdir()
            folder = folder.parent


def move_asset(args) -> Result:
    """near mv: all or nothing. Afterwards every scene, prefab, material and model must still load."""
    log = new_log("mv")
    env = build.environment()
    move = plan(ROOT, args.source, args.target)
    assets = ROOT / "assets"
    # The check puts the edited files in canonical form, so all of the JSON may change.
    before = {path: path.read_bytes() for path in [*move.edits, *assets.rglob("*.json")]}
    moved_back = {new: old for old, new in move.files.items()}

    def undo() -> None:
        for new, old in moved_back.items():
            if (assets / new).exists():
                (assets / old).parent.mkdir(parents=True, exist_ok=True)
                (assets / new).rename(assets / old)
        remove_empty_folders(assets, moved_back)
        for path, content in before.items():
            if not path.exists() or path.read_bytes() != content:
                if path.relative_to(ROOT).as_posix().removeprefix("assets/") not in moved_back:
                    path.write_bytes(content)

    try:
        apply(ROOT, move)
        problems = check.check_assets(env, True, log, args.preset)
    except BaseException:
        undo()
        raise
    if problems:
        undo()
        return Result(False, "nothing was moved: these problems would be left, or were already there", problems[:30],
                      {"problems": problems}, log)
    edited = sorted(path.relative_to(ROOT).as_posix() for path in move.edits)
    details = [f"{old} -> {new}" for old, new in move.files.items()]
    details += [f"corrected {name}" for name in edited]
    if move.mentions:
        details += ["still named in:", *move.mentions[:40]]
    return Result(True, f"{len(move.files)} file(s) moved, {len(edited)} corrected", details,
                  {"moved": move.files, "corrected": edited, "mentions": move.mentions}, log)
