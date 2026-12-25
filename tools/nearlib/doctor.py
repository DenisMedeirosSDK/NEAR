"""near doctor: checks that the machine can build and run the project."""

from __future__ import annotations

import os
import re
import sys
from dataclasses import dataclass

from . import python_version, toolchain
from .common import IS_WINDOWS, ROOT, NearError, Result, run

OK, WARN, FAIL = "ok", "warn", "fail"


@dataclass
class Check:
    name: str
    status: str
    detail: str
    fix: str = ""


def _version(path: str, env: dict, args=("--version",)) -> str:
    output = run([path, *args], env=env, timeout=30).output
    match = re.search(r"\d+\.\d+(\.\d+)*", output)
    return match.group(0) if match else "unknown"


def _as_tuple(version: str) -> tuple[int, ...]:
    return tuple(int(p) for p in version.split(".") if p.isdigit())


def check_tool(name: str, env: dict, *, minimum: str = "", required: bool = True, fix: str = "") -> Check:
    path = toolchain.find_tool(name, env)
    missing = FAIL if required else WARN
    if not path:
        return Check(name, missing, "not found", fix)
    version = _version(path, env)
    if minimum and _as_tuple(version) < _as_tuple(minimum):
        return Check(name, missing, f"{version}, needs {minimum} or newer", fix)
    return Check(name, OK, version)


def check_python() -> Check:
    problem = python_version.problem()
    return Check("python", FAIL if problem else OK, ".".join(map(str, sys.version_info[:3])), problem)


def check_gpu(env: dict) -> Check:
    fix = "update the GPU driver; needed from phase 2 on"
    path = toolchain.find_tool("vulkaninfo", env)
    if not path:
        return Check("vulkan", WARN, "vulkaninfo not found", fix)
    output = run([path, "--summary"], env=env, timeout=30).output
    names = re.findall(r"deviceName\s*=\s*(.+)", output)
    versions = re.findall(r"apiVersion\s*=\s*(\d+\.\d+\.\d+)", output)
    if not names or not versions:
        return Check("vulkan", WARN, "no device reported", fix)
    good = _as_tuple(versions[0]) >= (1, 3)
    return Check("vulkan", OK if good else WARN, f"{names[0].strip()}, Vulkan {versions[0]}", "" if good else fix)


def collect() -> list[Check]:
    checks = [check_python()]
    try:
        env = toolchain.build_environment()
        if IS_WINDOWS:
            checks.append(Check("msvc", OK, env["VCTOOLSVERSION"]))
    except NearError as error:
        checks.append(Check("msvc", FAIL, "not usable", str(error)))
        env = dict(os.environ)

    if IS_WINDOWS:
        llvm = "add 'C++ Clang Compiler for Windows' in the Visual Studio Installer"
        checks.append(check_tool("clang-cl", env, minimum="19", required=False, fix=llvm))
    else:
        llvm = "install clang and clang-tools from your distribution or apt.llvm.org"
        compilers = [check_tool("clang++", env, minimum="19", required=False, fix=llvm),
                     check_tool("g++", env, minimum="14", required=False, fix="install g++-14 or newer")]
        checks += compilers
        if all(c.status != OK for c in compilers):
            checks.append(Check("compiler", FAIL, "no usable C++23 compiler", "install clang 19+ or gcc 14+"))
        # vcpkg's X11 ports use the system's X11 development packages, and build the rest with autotools.
        autotools = "sudo apt install autoconf autoconf-archive automake libtool libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxfixes-dev libxi-dev libxss-dev libxtst-dev libxrender-dev libfribidi-dev"
        checks += [check_tool(tool, env, fix=autotools) for tool in ("autoconf", "automake", "libtoolize")]
    checks += [
        check_tool("cmake", env, minimum="3.28", fix="https://cmake.org/download"),
        check_tool("ninja", env, minimum="1.11", fix="https://ninja-build.org"),
        check_tool("git", env, fix="https://git-scm.com"),
        check_tool("git-lfs", env, fix="https://git-lfs.com"),
        check_tool("clang-format", env, required=False, fix=llvm),
        check_tool("clang-tidy", env, required=False, fix=llvm),
        check_tool("ccache", env, required=False, fix="optional, speeds up rebuilds: https://ccache.dev"),
        check_gpu(env),
    ]
    if problem := toolchain.folder_problem(str(ROOT)):
        checks.append(Check("folder", FAIL, "path too long", problem))
    return checks


def doctor(_args) -> Result:
    checks = collect()
    details = []
    for c in checks:
        details.append(f"[{c.status:4}] {c.name}: {c.detail}")
        if c.status != OK and c.fix:
            details.append(f"       fix: {c.fix}")
    failed = [c.name for c in checks if c.status == FAIL]
    warned = [c.name for c in checks if c.status == WARN]
    if failed:
        summary = f"missing requirements: {', '.join(failed)}"
    else:
        summary = "machine ready" + (f", optional items missing: {', '.join(warned)}" if warned else "")
    return Result(not failed, summary, details, {"checks": [vars(c) for c in checks]})
