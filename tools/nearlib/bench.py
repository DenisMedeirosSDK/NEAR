"""near bench: measures fixed scenes and compares with the times kept for this machine in tests/bench/."""

from __future__ import annotations

import json
import re
from dataclasses import dataclass
from pathlib import Path

from . import build
from .common import IS_WINDOWS, NEAR_DIR, OUT_DIR, ROOT, NearError, Result, new_log, rel, run
from .sim import ASSETS, app_exe, cook_assets

# docs/OTIMIZACOES.md, section 2.
WORSE = 0.10
# Smaller differences than this, in milliseconds, are noise. Measured with three benches of 5 runs of the same
# build: p50 moved up to 2.5% and p99 up to 8%, always less than this in the short times.
FLOOR = {"p50": 0.01, "p99": 0.05}
# Per frame at 60 FPS, in milliseconds.
MEMORY_MIB = 4608  # docs/OTIMIZACOES.md, section 2
BUDGET = {"tick": 4.0, "extract": 0.5, "record": 3.0, "cpu": 9.0, "gpu frame": 14.7}


@dataclass(frozen=True)
class Bench:
    scene: str
    arguments: tuple[str, ...]


BENCHES = {
    # 392 boxes and balls, and four players who walk into them.
    "many_bodies": Bench("many_bodies", ("--bots", "4", "--warmup", "60")),
    # 400 models of 16 thousand triangles, from near to far.
    "many_meshes": Bench("many_meshes", ("--warmup", "10")),
    # 300 lamps that reach from 3 to 7 meters, seen by one player and by four.
    "many_lights": Bench("many_lights", ("--warmup", "10")),
    "many_lights_4": Bench("many_lights", ("--bots", "4", "--players", "4", "--warmup", "10")),
    # 64 fires with smoke and embers, seen by one player and by four.
    "fx_heavy": Bench("fx_heavy", ("--warmup", "180")),
    "fx_heavy_4": Bench("fx_heavy", ("--bots", "4", "--players", "4", "--warmup", "180")),
    # A match of four on a divided screen, from the end of the countdown.
    "split_4": Bench("arena", ("--bots", "4", "--players", "4", "--warmup", "240")),
}


def cpu_name() -> str:
    if IS_WINDOWS:
        import winreg
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r"HARDWARE\DESCRIPTION\System\CentralProcessor\0") as key:
            return str(winreg.QueryValueEx(key, "ProcessorNameString")[0])
    for line in Path("/proc/cpuinfo").read_text(encoding="utf-8").splitlines():
        if line.startswith("model name"):
            return line.split(":", 1)[1]
    return "unknown cpu"


def machine(cpu: str, gpu: str) -> str:
    """A file name from the models of the machine: never its network name, which is private."""
    cpu = re.sub(r"\((r|tm)\)|\bcpu\b|@.*", " ", cpu.lower())
    gpu = gpu.split(" (")[0].lower()
    return "_".join(re.findall(r"[a-z0-9]+", f"{cpu} {gpu}"))


def best(runs: list[dict]) -> dict:
    """The fastest run of each time: whatever else the machine does only makes a run slower."""
    return {name: {key: round(min(r["ms"][name][key] for r in runs if name in r["ms"]), 4) for key in times}
            for name, times in runs[0]["ms"].items()}


def compare(now: dict, before: dict) -> list[str]:
    """What got worse than the limits, one line for each."""
    worse = []
    for name, times in before.items():
        if name not in now:
            worse.append(f"{name}: was measured before and is missing now")
            continue
        for key, floor in FLOOR.items():
            old, new = times[key], now[name][key]
            if new > old * (1 + WORSE) and new - old > floor:
                worse.append(f"{name} {key}: {old:.3f} -> {new:.3f} ms ({(new / old - 1) * 100:+.0f}%)")
    return worse


def table(now: dict, before: dict | None) -> list[str]:
    lines = [f"  {'ms':<12}{'p50':>8}{'p99':>8}{'max':>8}{'budget':>8}" + ("   p50 before" if before else "")]
    for name, times in now.items():
        budget = BUDGET.get(name)
        line = f"  {name:<12}{times['p50']:>8.3f}{times['p99']:>8.3f}{times['max']:>8.3f}"
        line += f"{budget:>8.1f}" if budget else " " * 8
        if before and name in before:
            line += f"{before[name]['p50']:>13.3f}"
        if budget and times["p99"] > budget:
            line += "  over the budget"
        lines.append(line)
    return lines


def bench(args) -> Result:
    names = args.names or list(BENCHES)
    unknown = [name for name in names if name not in BENCHES]
    if unknown:
        raise NearError(f"no benchmark named '{unknown[0]}'; there are: {', '.join(BENCHES)}")
    env = build.environment()
    built = build.build_preset(args.preset, env)
    if not built.ok:
        return built
    log = new_log("bench")
    problems, _ = cook_assets(args.preset, env, log)
    if problems:
        return Result(False, "the assets could not be cooked", problems, log=log)
    runs: dict[str, list[dict]] = {name: [] for name in names}
    # One round of all, and then another, so that a busy moment of the machine does not fall on one of them.
    for _ in range(args.runs):
        for name in names:
            chosen = BENCHES[name]
            output = OUT_DIR / "bench" / f"{name}.json"
            result = run([str(app_exe("near_bench", args.preset)), "--scene",
                          rel(ASSETS / "scenes" / f"{chosen.scene}.json"), "--output", str(output),
                          "--cache", rel(NEAR_DIR / "cache"), "--slow-us", str(args.slow_us), *chosen.arguments],
                         env=env, log=log, timeout=args.timeout, cwd=ROOT)
            if not result.ok:
                lines = [line for line in result.output.strip().splitlines() if line.strip()]
                return Result(False, f"near_bench failed with code {result.code} in {name}", lines[-30:], log=log)
            runs[name].append(json.loads(output.read_text(encoding="utf-8")))

    path = ROOT / "tests" / "bench" / f"{machine(cpu_name(), runs[names[0]][0]['gpu'])}.json"
    kept = json.loads(path.read_text(encoding="utf-8")) if path.is_file() else {}
    details, worse, new = [], 0, []
    measured = {}
    for name in names:
        now = {"preset": args.preset, "hash": runs[name][0]["hash"],
               "memory_mib": runs[name][0]["memory_mib"],
               "triangles": runs[name][0]["triangles"], "ms": best(runs[name])}
        measured[name] = now
        before = kept.get(name)
        details.append(f"{name}:")
        details += table(now["ms"], before["ms"] if before else None)
        was = f", {before['memory_mib']} before" if before and "memory_mib" in before else ""
        details.append(f"  video memory: {now['memory_mib']} MiB of {MEMORY_MIB}{was}")
        was = f", {before['triangles']} before" if before and "triangles" in before else ""
        details.append(f"  triangles: {now['triangles']} in the last frame{was}")
        if before is None:
            new.append(name)
            continue
        if before["preset"] != args.preset:
            raise NearError(f"the times of {name} were kept with --preset {before['preset']}, and compare only with it")
        if before["hash"] != now["hash"]:
            details.append("  the simulation is not the one of the times kept, so part of a difference may be "
                           "the game doing something else")
        found = compare(now["ms"], before["ms"])
        details += [f"  WORSE {line}" for line in found]
        worse += len(found)
    data = {"benches": measured, "reference": rel(path)}
    if args.update:
        kept.update(measured)
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(json.dumps(dict(sorted(kept.items())), indent=2) + "\n", encoding="utf-8", newline="\n")
        return Result(True, f"kept the times of {', '.join(names)} in {rel(path)}", details, data, log=log)
    if worse:
        return Result(False, f"{worse} time(s) got worse than {WORSE:.0%}; if it is worth it, say why in the commit "
                             "and keep the new ones with --update", details, data, log=log)
    if new:
        return Result(True, f"measured; nothing to compare with for {', '.join(new)} on this machine: keep these "
                            "with --update", details, data, log=log)
    return Result(True, f"no time got worse than {WORSE:.0%}", details, data, log=log)
