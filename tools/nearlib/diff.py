"""near diff-state: what differs between two state dumps (near sim --dump, near replay --dump)."""

from __future__ import annotations

import json
from pathlib import Path

from .common import NearError, Result


def _load(path: str) -> dict:
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except FileNotFoundError:
        raise NearError(f"dump '{path}' not found") from None
    except json.JSONDecodeError as error:
        raise NearError(f"{path}:{error.lineno}:{error.colno}: not valid JSON: {error.msg}") from None
    if not isinstance(data, dict) or not isinstance(data.get("entities"), dict):
        raise NearError(f"{path}: not a state dump (needs an 'entities' object)")
    return data


def _short(value) -> str:
    return json.dumps(value, ensure_ascii=False, separators=(", ", ": "))


def _walk(path: str, a, b, out: list[str]) -> None:
    if isinstance(a, dict) and isinstance(b, dict):
        for key in list(a) + [k for k in b if k not in a]:
            if key not in b:
                out.append(f"{path}.{key}: only in A")
            elif key not in a:
                out.append(f"{path}.{key}: only in B")
            else:
                _walk(f"{path}.{key}", a[key], b[key], out)
    elif a != b:
        out.append(f"{path}: {_short(a)} -> {_short(b)}")


def compare(a: dict, b: dict) -> tuple[list[str], set[str]]:
    """Differences as lines, and the components involved."""
    lines: list[str] = []
    components: set[str] = set()
    if a.get("tick") != b.get("tick"):
        lines.append(f"tick: {a.get('tick')} -> {b.get('tick')}")
    ea, eb = a["entities"], b["entities"]
    for name in sorted(set(ea) | set(eb)):
        if name not in eb:
            lines.append(f"{name}: only in A")
            continue
        if name not in ea:
            lines.append(f"{name}: only in B")
            continue
        ca, cb = ea[name], eb[name]
        for component in list(ca) + [c for c in cb if c not in ca]:
            found: list[str] = []
            if component not in cb:
                found.append(f"{name}.{component}: only in A")
            elif component not in ca:
                found.append(f"{name}.{component}: only in B")
            else:
                _walk(f"{name}.{component}", ca[component], cb[component], found)
            if found:
                components.add(component)
            lines += found
    return lines, components


def diff_state(args) -> Result:
    a, b = _load(args.a), _load(args.b)
    lines, components = compare(a, b)
    data = {"differences": len(lines), "components": sorted(components)}
    if not lines:
        return Result(True, f"same state (tick {a.get('tick')})", data=data)
    shown = lines[: args.max]
    if len(lines) > args.max:
        shown.append(f"... and {len(lines) - args.max} more (--max to show them)")
    where = f"; components: {', '.join(sorted(components))}" if components else ""
    # Different states are the answer, not a failure of the command; the exit code says "they differ".
    return Result(False, f"{len(lines)} difference(s){where}", shown, data)
