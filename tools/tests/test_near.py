"""Tests for the near command line. Run: python -m unittest discover -s tools/tests"""

import ast
import contextlib
import io
import json
import re
import runpy
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from nearlib import bench, build, check, cli, common, diff, doctor, move, pack, python_version, sim, tidy_cache, toolchain, watch  # noqa: E402


def call(*argv):
    out = io.StringIO()
    with contextlib.redirect_stdout(out), mock.patch.object(cli, "setup_stdio"):
        code = cli.main(list(argv))
    return code, out.getvalue()


class DoctorTest(unittest.TestCase):
    def test_missing_required_tool_fails_and_names_it(self):
        real = toolchain.find_tool
        with mock.patch.object(toolchain, "find_tool", lambda n, e: None if n == "cmake" else real(n, e)):
            code, out = call("doctor", "--json")
        report = json.loads(out)
        self.assertEqual(code, 1)
        self.assertFalse(report["ok"])
        self.assertIn("cmake", report["summary"])

    def test_old_version_is_rejected(self):
        with mock.patch.object(doctor, "_version", return_value="3.9.1"):
            env = {"PATH": str(Path(sys.executable).parent)}
            check = doctor.check_tool(Path(sys.executable).name, env, minimum="3.28")
        self.assertEqual(check.status, doctor.FAIL)

    def test_missing_optional_tool_is_only_a_warning(self):
        check = doctor.check_tool("surely-not-installed", {"PATH": ""}, required=False)
        self.assertEqual(check.status, doctor.WARN)


def imported_by(code):
    """The top-level modules a script imports, wherever the import is."""
    names = set()
    for node in ast.walk(ast.parse(code)):
        if isinstance(node, ast.Import):
            names |= {alias.name.split(".")[0] for alias in node.names}
        elif isinstance(node, ast.ImportFrom) and not node.level:
            names.add(node.module.split(".")[0])
    return names


class PythonTest(unittest.TestCase):
    def test_old_python_is_refused_with_what_to_do(self):
        problem = python_version.problem((3, 9, 13), "C:/old/python.exe")
        for part in ("3.11 or newer", "3.9.13", "C:/old/python.exe", "python.org"):
            self.assertIn(part, problem)
        self.assertEqual(python_version.problem((3, 11, 0)), "")
        self.assertEqual(python_version.problem((3, 14, 2)), "")

    def test_near_checks_the_version_before_importing_the_rest(self):
        with mock.patch.object(python_version, "MINIMUM", (99, 0)), \
             mock.patch.dict(sys.modules, {"nearlib.cli": None}), self.assertRaises(SystemExit) as stop:
            runpy.run_path(str(common.ROOT / "tools" / "near.py"))
        self.assertIn("99.0 or newer", stop.exception.code)

    def test_doctor_shows_the_version(self):
        self.assertEqual(doctor.check_python().status, doctor.OK)
        with mock.patch.object(python_version, "MINIMUM", (99, 0)):
            self.assertEqual(doctor.check_python().status, doctor.FAIL)

    # Whoever clones the project installs nothing with pip. If a library is ever worth it, pin its exact version in
    # requirements.txt and make setup, the CI and docs/GUIA.md install it.
    def test_scripts_need_only_what_comes_with_python(self):
        folders = [f for f in common.ROOT.iterdir() if f.is_dir() and not f.name.startswith(".")]
        scripts = [script for folder in folders for script in folder.rglob("*.py")]
        self.assertGreater(len(scripts), 10)
        foreign = []
        for script in scripts:
            ours = {f.stem for f in script.parent.iterdir()} | {"nearlib"}
            foreign += [f"{script.relative_to(common.ROOT).as_posix()}: {name}"
                        for name in sorted(imported_by(script.read_text(encoding="utf-8")))
                        if name not in sys.stdlib_module_names and name not in ours]
        self.assertEqual(foreign, [])
        self.assertEqual(imported_by("import os.path\ndef f():\n    from numpy.linalg import norm"), {"os", "numpy"})


class VisualStudioTest(unittest.TestCase):
    """The same project opens in Visual Studio, as a folder, from CMakePresets.json and launch.vs.json."""

    def test_it_compiles_with_the_toolset_of_the_libraries(self):
        presets = json.loads((common.ROOT / "CMakePresets.json").read_text(encoding="utf-8"))
        base = next(p for p in presets["configurePresets"] if p["name"] == "base")
        self.assertIn(f"version={toolchain.MSVC_TOOLSET}", base["toolset"]["value"].split(","))
        for triplet in (common.ROOT / "cmake" / "triplets").glob("x64-windows-*.cmake"):
            text = triplet.read_text(encoding="utf-8")
            if "include(" not in text:
                self.assertIn(f"VCPKG_PLATFORM_TOOLSET_VERSION {toolchain.MSVC_TOOLSET})", text, triplet.name)

    @unittest.skipUnless(common.IS_WINDOWS, "Visual Studio")
    def test_it_opens_with_dev_unless_the_person_chose_another(self):
        with tempfile.TemporaryDirectory() as folder:
            chosen = Path(folder) / ".vs" / "ProjectSettings.json"
            build.choose_preset_in_visual_studio(Path(folder))
            self.assertEqual(json.loads(chosen.read_text(encoding="utf-8")), {"CurrentProjectSetting": "dev"})
            chosen.write_text('{"CurrentProjectSetting": "debug"}', encoding="utf-8")
            build.choose_preset_in_visual_studio(Path(folder))
            self.assertIn("debug", chosen.read_text(encoding="utf-8"))

    def test_what_it_starts_exists(self):
        launch = json.loads((common.ROOT / "launch.vs.json").read_text(encoding="utf-8"))
        cmake = "".join((common.ROOT / f / "CMakeLists.txt").read_text(encoding="utf-8") for f in ("apps", "tests"))
        self.assertTrue(launch["configurations"])
        for entry in launch["configurations"]:
            name = entry["projectTarget"].split(".exe")[0]
            self.assertEqual(entry["projectTarget"], f"{name}.exe (bin\\{name}.exe)")
            self.assertIn(f"add_executable({name} ", cmake.replace("\n", " "))


class ToolPathTest(unittest.TestCase):
    def test_user_cmake_stays_ahead_of_the_visual_studio_copy(self):
        import os
        import tempfile
        with tempfile.TemporaryDirectory() as user, tempfile.TemporaryDirectory() as bundled:
            name = "cmake.exe" if common.IS_WINDOWS else "cmake"
            for folder in (user, bundled):
                tool = Path(folder) / name
                tool.write_text("")
                tool.chmod(0o755)
            path = toolchain.prefer_user_tools(os.pathsep.join([bundled, user]), user, ("cmake",))
            self.assertEqual(path.split(os.pathsep)[0], user)
            self.assertEqual(toolchain.prefer_user_tools(bundled, "", ("cmake",)), bundled)


class TidyCacheTest(unittest.TestCase):
    def test_a_changed_header_or_command_is_linted_again(self):
        import tempfile
        with tempfile.TemporaryDirectory(dir=common.ROOT) as folder:
            root = Path(folder).resolve()
            unit, header = root / "a.cpp", root / "a.h"
            unit.write_text("int a;")
            header.write_text("int h;")
            command = {"file": str(unit), "output": "a.obj", "command": "cl a.cpp"}

            def cache():
                (root / "compile_commands.json").write_text(json.dumps([command]))
                listing = f"a.obj: #deps 2, deps mtime 1 (VALID)\n    {unit}\n    {header}\n"
                result = common.ProcessResult(0, listing, 0.0, False)
                with mock.patch.object(tidy_cache, "run", return_value=result):
                    return tidy_cache.TidyCache(root, unit, {}, root / "cache.json")

            first = cache()
            self.assertFalse(first.is_clean(first.key(unit)))
            first.add_clean(first.key(unit))
            first.save()
            self.assertTrue(cache().is_clean(cache().key(unit)))
            header.write_text("int changed;")
            self.assertFalse(cache().is_clean(cache().key(unit)))
            header.write_text("int h;")
            command["command"] = "cl /W4 a.cpp"
            self.assertFalse(cache().is_clean(cache().key(unit)))

    def test_a_file_without_known_headers_is_always_linted(self):
        self.assertEqual(tidy_cache.parse_deps("a.obj: #deps 1, deps mtime 1 (STALE)\n    a.h\n"), {})


class RunTest(unittest.TestCase):
    def test_timeout_is_a_failure(self):
        result = common.run([sys.executable, "-c", "import time; time.sleep(120)"], timeout=0.5)
        self.assertTrue(result.timed_out)
        self.assertFalse(result.ok)
        self.assertLess(result.seconds, 60)  # long before it ends, also on a busy machine

    def test_unknown_program_explains_the_fix(self):
        with self.assertRaisesRegex(common.NearError, "doctor"):
            common.run(["surely-not-installed"])


class ErrorParsingTest(unittest.TestCase):
    def check(self, line, expected):
        errors = build.parse_errors(f"[1/2] Building\n{line}\n{line}\nninja: build stopped\n")
        self.assertEqual(len(errors), 1, errors)
        self.assertIn(expected, errors[0])

    def test_compilers(self):
        self.check(r"D:\x\a.cpp(12): error C2065: 'y': undeclared identifier", "a.cpp:12: error C2065: 'y'")
        self.check(r"D:\x\a.cpp(12,3): fatal error C1083: cannot open", "a.cpp:12: fatal error C1083")
        self.check(r"D:\x\a.cpp(12,3): error: unknown type", "a.cpp:12: error: unknown type")
        self.check("/x/a.cpp:12:3: error: unknown type", "a.cpp:12: error: unknown type")

    def test_linkers(self):
        self.check("a.obj : error LNK2019: unresolved external symbol f", "LNK2019")
        self.check("lld-link: error: undefined symbol: f", "undefined symbol: f")
        self.check("a.cpp:(.text+0x5): undefined reference to `f()'", "undefined reference")

    def test_shaders(self):
        self.check("error[E30027]: member not found\n  --> D:/x/a.slang:23:26\n   |\n23 | return v.colour;\n"
                   "   |          ^^^^^^ 'colour' is not a member of 'Vertex'.\n---'",
                   "a.slang:23: error E30027: member not found ('colour' is not a member of 'Vertex'.)")

    def test_warning_promoted_to_error_shows_the_cause(self):
        output = ("a.cpp(3): error C2220: the following warning is treated as an error\n"
                  "a.cpp(3): warning C4100: 'x': unreferenced parameter\n")
        errors = build.parse_errors(output)
        self.assertEqual(len(errors), 1)
        self.assertIn("a.cpp:3: warning C4100", errors[0])

    def test_warnings_are_not_errors(self):
        self.assertEqual(build.parse_errors("a.cpp(1): warning C4100: unused"), [])


class DiffStateTest(unittest.TestCase):
    def test_reports_fields_entities_and_components(self):
        a = {"tick": 5, "entities": {"crate": {"transform": {"position": [0, 1, 0], "scale": [1, 1, 1]}},
                                     "gone": {"mover": {}}}}
        b = {"tick": 5, "entities": {"crate": {"transform": {"position": [0, 2, 0], "scale": [1, 1, 1]},
                                               "mover": {"velocity": [1, 0, 0]}}}}
        lines, components = diff.compare(a, b)
        self.assertEqual(lines, ["crate.transform.position: [0, 1, 0] -> [0, 2, 0]", "crate.mover: only in B",
                                 "gone: only in A"])
        self.assertEqual(components, {"transform", "mover"})
        self.assertEqual(diff.compare(a, a), ([], set()))


class BenchTest(unittest.TestCase):
    def test_only_what_got_clearly_worse_is_reported(self):
        before = {"tick": {"p50": 1.0, "p99": 2.0, "max": 3.0}, "hud": {"p50": 0.002, "p99": 0.01, "max": 1.0}}
        same = {"tick": {"p50": 1.09, "p99": 2.19, "max": 9.0}, "hud": {"p50": 0.004, "p99": 0.02, "max": 9.0}}
        self.assertEqual(bench.compare(same, before), [])
        slow = {"tick": {"p50": 1.2, "p99": 2.0, "max": 3.0}, "hud": before["hud"]}
        self.assertEqual(bench.compare(slow, before), ["tick p50: 1.000 -> 1.200 ms (+20%)"])
        self.assertEqual(len(bench.compare({"tick": before["tick"]}, before)), 1)

    def test_the_fastest_run_counts(self):
        runs = [{"ms": {"tick": {"p50": p50, "p99": p99}}} for p50, p99 in ((2.0, 3.0), (1.0, 5.0))]
        self.assertEqual(bench.best(runs), {"tick": {"p50": 1.0, "p99": 3.0}})

    def test_machine_is_named_by_its_models(self):
        self.assertEqual(bench.machine("Intel(R) Xeon(R) CPU E5-2680 v4 @ 2.40GHz", "NVIDIA GeForce GTX 1060 6GB"),
                         "intel_xeon_e5_2680_v4_nvidia_geforce_gtx_1060_6gb")

    def test_unknown_name_lists_the_ones_that_exist(self):
        code, out = call("bench", "nothing")
        self.assertEqual(code, 1)
        self.assertIn("many_bodies, many_meshes, many_lights, many_lights_4, fx_heavy, fx_heavy_4, split_4", out)


class CookTest(unittest.TestCase):
    def cook_with(self, code: int, output: str) -> tuple[list[str], str]:
        done = common.ProcessResult(code, output, 0.1)
        with mock.patch.object(sim, "run", return_value=done):
            return sim.cook_assets("dev", {}, Path("cook.log"))

    def test_problems_come_without_the_rest_of_the_output(self):
        problems, _ = self.cook_with(1, "error: a.glb is bad\ncooked b.glb\n1 cooked, 0 up to date, 1 failed\n")
        self.assertEqual(problems, ["a.glb is bad"])

    def test_a_crash_is_a_problem_even_without_an_error_line(self):
        problems, _ = self.cook_with(139, "call stack:\n")
        self.assertEqual(problems, ["near_cooker failed with code 139", "call stack:"])

    def test_success_gives_the_summary(self):
        self.assertEqual(self.cook_with(0, "3 cooked, 0 up to date\n"), ([], "3 cooked, 0 up to date"))


class WatchTest(unittest.TestCase):
    def setUp(self):
        import tempfile
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        root = Path(folder.name)
        for name in ("assets/materials", "assets/_source", "shaders", "watch"):
            (root / name).mkdir(parents=True)
        self.root = root
        self.watcher = watch.Watcher("dev", {}, root / "log", root / "watch", root / "assets", root / "shaders")
        self.cooks: list[tuple[list[str], list[str]]] = []
        for patch in (mock.patch.object(watch, "run_cooker", side_effect=lambda *_: self.cooks.pop(0)),
                      mock.patch.object(sys, "stderr", io.StringIO())):
            patch.start()
            self.addCleanup(patch.stop)

    def told(self) -> list[str]:
        """After two looks: the first sees the change, the second sees that it is over."""
        self.watcher.file.write_text("", encoding="utf-8")
        self.watcher.step()
        self.assertEqual(self.watcher.file.read_text(encoding="utf-8"), "")
        self.watcher.step()
        return self.watcher.file.read_text(encoding="utf-8").splitlines()

    def test_nothing_changed(self):
        self.assertEqual(self.told(), [])

    def test_a_texture_is_ready_before_the_material_that_uses_it(self):
        (self.root / "assets/materials/gold.json").write_text("{}")
        (self.root / "assets/wood.png").write_bytes(b"x")
        (self.root / "assets/_source/make.py").write_text("")
        self.cooks = [([], ["cooked wood.png", "1 cooked, 0 up to date"])]
        self.assertEqual(self.told(), ["changed wood.png", "changed materials/gold.json"])
        self.assertEqual(self.told(), [])

    def test_a_document_is_not_cooked(self):
        (self.root / "assets/menu.rml").write_text("<rml/>")
        (self.root / "assets/menu.rcss").write_text("p {}")
        self.assertEqual(self.told(), ["changed menu.rcss", "changed menu.rml"])  # and no cook was expected

    def test_a_problem_is_told_until_it_is_fixed(self):
        (self.root / "assets/wood.png").write_bytes(b"x")
        self.cooks = [(["wood.png:\n not a picture"], [])]
        self.assertEqual(self.told(), ["clear", "problem wood.png: not a picture"])
        (self.root / "assets/materials/gold.json").write_text("{}")
        self.assertEqual(self.told(), ["changed materials/gold.json"])
        (self.root / "assets/wood.png").write_bytes(b"good")
        self.cooks = [([], ["cooked wood.png"])]
        self.assertEqual(self.told(), ["changed wood.png", "clear"])

    def test_the_shader_command_comes_from_the_build(self):
        common_part = ("slangc.exe D:/e/scene.slang -target spirv -g2 -source-embed-style u32 -source-embed-name "
                       "nr_spv_scene -depfile D:/b/scene.spv.h.d -o D:/b/scene.spv.h")
        command = watch.slangc_command(rf'cmd.exe /C "cd /D D:\b && D:\t\{common_part} && cmake -E x"',
                                       Path("out.spv"), windows=True)
        self.assertEqual(command, [r"D:\t\slangc.exe", "D:/e/scene.slang", "-target", "spirv", "-g2", "-o", "out.spv"])
        command = watch.slangc_command("cd /b && /t/slangc /e/ui.slang -g2 -depfile /b/ui.d -o /b/ui.spv.h && cmake",
                                       Path("out.spv"), windows=False)
        self.assertEqual(command, ["/t/slangc", "/e/ui.slang", "-g2", "-o", "out.spv"])


class MoveTest(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.write("assets/models/crate.glb", "crate")
        self.write("assets/models/crown.glb", "crown")
        self.write("assets/prefabs/crate.json", '{"model": "models/crate.glb", "other": "models/crate.glb2"}')
        self.write("assets/scenes/a.json", '{"model": "models/crown.glb"}')
        self.write("assets/CREDITS.md", "| `models/crate.glb`, `models/crown.glb` | made |")
        self.write("tests/a_test.cpp", 'load("models/crate.glb");\nload(folder / "crate.glb");')
        self.write("docs/PLANO.md", "o modelo models/crate.glb")

    def write(self, name: str, text: str) -> None:
        path = self.root / name
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_bytes(text.encode())

    def read(self, name: str) -> str:
        return (self.root / name).read_text(encoding="utf-8")

    def move(self, source: str, target: str):
        planned = move.plan(self.root, source, target)
        move.apply(self.root, planned)
        return planned

    def test_corrects_who_names_the_asset_and_lists_the_rest(self):
        done = self.move("models/crate.glb", "models/props/box.glb")
        self.assertEqual(self.read("assets/models/props/box.glb"), "crate")
        self.assertFalse((self.root / "assets/models/crate.glb").exists())
        self.assertEqual(self.read("assets/prefabs/crate.json"),
                         '{"model": "models/props/box.glb", "other": "models/crate.glb2"}')
        self.assertEqual(self.read("assets/scenes/a.json"), '{"model": "models/crown.glb"}')
        self.assertEqual(self.read("assets/CREDITS.md"), "| `models/props/box.glb`, `models/crown.glb` | made |")
        self.assertIn('load("models/props/box.glb");', self.read("tests/a_test.cpp"))
        self.assertEqual(done.mentions, ['tests/a_test.cpp:2: load(folder / "crate.glb");',
                                         "docs/PLANO.md:1: o modelo models/crate.glb"])

    def test_moves_a_folder_and_back(self):
        self.write("assets/models/props/deep/a.glb", "a")
        self.write("assets/scenes/b.json", '["models/props/deep/a.glb"]')
        self.move("assets/models/props", "models/things")
        self.assertEqual(self.read("assets/scenes/b.json"), '["models/things/deep/a.glb"]')
        self.assertFalse((self.root / "assets/models/props").exists())
        self.move("models/things/deep/a.glb", "models")  # into a folder, with the same name
        self.assertEqual(self.read("assets/scenes/b.json"), '["models/a.glb"]')
        self.assertFalse((self.root / "assets/models/things").exists())
        self.assertTrue((self.root / "assets/models").exists())

    def test_corrects_the_links_of_documents(self):
        self.write("assets/textures/a.png", "a")
        self.write("assets/ui/fonts/b.ttf", "b")
        self.write("assets/ui/base.rcss", "@font-face { src: ui/fonts/b.ttf; }")
        self.write("assets/ui/menu.json", "{}")
        self.write("assets/ui/menu.rml", '<link href="base.rcss"/><img src="../textures/a.png"/><img src="/textures/a.png"/>')
        self.move("textures/a.png", "textures/stone/c.png")
        self.move("ui/fonts/b.ttf", "ui/fonts/d.ttf")
        self.assertEqual(self.read("assets/ui/base.rcss"), "@font-face { src: ui/fonts/d.ttf; }")
        self.move("ui/menu.rml", "ui/screens/menu.rml")  # with its example
        self.assertTrue((self.root / "assets/ui/screens/menu.json").exists())
        self.assertEqual(self.read("assets/ui/screens/menu.rml"),
                         '<link href="../base.rcss"/><img src="../../textures/stone/c.png"/>'
                         '<img src="/textures/stone/c.png"/>')

    def test_refuses_what_would_break(self):
        for source, target, reason in (("models/none.glb", "models/b.glb", "there are: models/crate.glb"),
                                       ("models/crate.glb", "models/crown.glb", "already exists"),
                                       ("models/crate.glb", "textures/crate.glb", "must stay in it"),
                                       ("models/crate.glb", "models/crate.png", "does not convert"),
                                       ("models/../crate.glb", "models/b.glb", "does not name an asset"),
                                       ("models", "models/b", "found by its name")):
            with self.subTest(source=source, target=target):
                with self.assertRaisesRegex(common.NearError, reason):
                    move.plan(self.root, source, target)

    def test_undoes_everything_when_an_asset_no_longer_loads(self):
        names = [p for p in self.root.rglob("*") if p.is_file()]
        before = {p: p.read_bytes() for p in names}

        def broken(env, fix, log, preset):
            self.assertTrue((self.root / "assets/prefabs/box.json").exists())
            self.write("assets/scenes/a.json", "rewritten by the check")
            return ["assets/scenes/a.json: broken"]

        self.write("assets/scenes/c.json", '["prefabs/crate.json"]')
        before[self.root / "assets/scenes/c.json"] = b'["prefabs/crate.json"]'
        with mock.patch.object(move, "ROOT", self.root), mock.patch.object(check, "check_assets", broken), \
                mock.patch.object(build, "environment", lambda: {}):
            code, out = call("mv", "prefabs/crate.json", "prefabs/box.json")
        self.assertEqual(code, 1)
        self.assertIn("nothing was moved", out)
        self.assertEqual({p: p.read_bytes() for p in self.root.rglob("*") if p.is_file()}, before)


class ReportTest(unittest.TestCase):
    def test_a_report_folder_gives_its_state_and_scene(self):
        import tempfile
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / "info.json").write_text('{"scene": "assets/scenes/sandbox.json"}', encoding="utf-8")
            with self.assertRaisesRegex(common.NearError, "a crash leaves no state"):
                sim.resolve_state(folder)
            state = Path(folder) / "now.state"
            state.write_bytes(b"x")
            self.assertEqual(sim.resolve_state(folder), (state.resolve(), "assets/scenes/sandbox.json"))
            self.assertEqual(sim.resolve_state(str(state)), (state.resolve(), None))

    def test_last_is_the_newest_report(self):
        import os
        import tempfile
        with tempfile.TemporaryDirectory() as folder, mock.patch.object(sim, "NEAR_DIR", Path(folder)):
            with self.assertRaisesRegex(common.NearError, "press F8"):
                sim.report_or_path("last")
            for i, name in enumerate(("b", "a")):
                path = Path(folder) / "reports" / name
                path.mkdir(parents=True)
                os.utime(path, (1000 + i, 1000 + i))
            self.assertEqual(sim.report_or_path("last").name, "a")


class LayerTest(unittest.TestCase):
    def test_simulation_may_not_include_presentation(self):
        problems = check.layer_problems("engine/sim/world.cpp", '#include "render/view.h"\n')
        self.assertEqual(len(problems), 1)
        self.assertIn("engine/sim/world.cpp:1: engine/sim may not include \"render/view.h\"", problems[0])

    def test_third_party_stays_in_its_module(self):
        text = '#include "core/log.h"\n#include <Jolt/Jolt.h>\n'
        self.assertEqual(check.layer_problems("engine/physics/body.cpp", text), [])
        problems = check.layer_problems("game/sim/player.cpp", text)
        self.assertEqual(len(problems), 1)
        self.assertIn("player.cpp:2: <Jolt/Jolt.h> may only be included in engine/physics", problems[0])

    def test_engine_never_includes_the_game(self):
        problems = check.layer_problems("engine/sim/world.cpp", '#include "game/sim/tick.h"\n')
        self.assertEqual(len(problems), 1)
        self.assertIn("engine/sim may not include \"game/sim/tick.h\"", problems[0])
        problems = check.layer_problems("game/sim/tick.cpp", '#include "game/present/hud.h"\n')
        self.assertEqual(len(problems), 1)
        self.assertEqual(check.layer_problems("apps/near_headless/main.cpp", '#include "game/sim/tick.h"\n'), [])
        problems = check.layer_problems("game/sim/tick.cpp", '#include "editor/document.h"\n')
        self.assertIn("allowed in: apps, editor, tests", problems[0])
        self.assertEqual(check.layer_problems("editor/document.cpp", '#include "editor/document.h"\n'), [])

    def test_unknown_module_must_be_declared(self):
        problems = check.layer_problems("engine/magic/thing.cpp", "")
        self.assertIn("not in tools/nearlib/layers.py", problems[0])

    def test_determinism_rules(self):
        self.assertTrue(check.layer_problems("engine/sim/ai.cpp", "int x = rand();\n"))
        self.assertTrue(check.layer_problems("game/sim/loot.cpp", "std::mt19937 gen;\n"))
        self.assertEqual(check.layer_problems("engine/sim/ai.cpp", "int x = brand();\n"), [])


class FormatTest(unittest.TestCase):
    def test_files_may_be_more_than_a_command_line_holds(self):
        env = toolchain.build_environment()
        if not toolchain.find_tool("clang-format", env):
            self.skipTest("no clang-format")
        with tempfile.TemporaryDirectory(prefix="ação ") as folder:
            good, bad = Path(folder) / "good.cpp", Path(folder) / "bad.cpp"
            good.write_text("int a = 0;\n", encoding="utf-8")
            bad.write_text("int   b=0;\n", encoding="utf-8")
            many = [good] * (40000 // len(str(good)))
            self.assertEqual(check.check_format(many, env, fix=False), [])
            problems = check.check_format([*many, bad], env, fix=False)
            self.assertEqual(len(problems), 1)
            self.assertIn("bad.cpp: not formatted", problems[0])
            check.check_format([*many, bad], env, fix=True)
            self.assertEqual(bad.read_text(encoding="utf-8"), "int b = 0;\n")

    def test_two_checks_at_once_do_not_mix_their_files(self):
        seen = []

        def another_check_starts_meanwhile(command, **_):
            if not seen:
                seen.append("")
                check.check_format([Path("second.cpp")], {}, fix=False)
            seen.append(Path(command[-1].removeprefix("--files=")).read_text(encoding="utf-8"))
            return mock.Mock(output="")

        with mock.patch.object(check, "run", another_check_starts_meanwhile), \
             mock.patch.object(toolchain, "find_tool", lambda name, env: name):
            check.check_format([Path("first.cpp")], {}, fix=False)
        self.assertEqual(seen, ["", "second.cpp", "first.cpp"])


@unittest.skipUnless(common.IS_WINDOWS, "only the compiler of Windows has the limit")
class LongFolderTest(unittest.TestCase):
    LONG = Path("C:/" + "a" * 80)

    def test_doctor_says_that_the_folder_is_too_long(self):
        with mock.patch.object(doctor, "ROOT", self.LONG):
            found = [c for c in doctor.collect() if c.name == "folder"]
        self.assertEqual([c.status for c in found], [doctor.FAIL])
        self.assertIn("83 characters", found[0].fix)
        self.assertEqual([c for c in doctor.collect() if c.name == "folder"], [])

    def test_nothing_is_downloaded_in_it(self):
        with (mock.patch.object(build, "ROOT", self.LONG), mock.patch.object(build, "vcpkg_ready", return_value=False),
              mock.patch.object(build, "run") as ran, self.assertRaises(common.NearError)):
            build.ensure_vcpkg({}, Path("unused.log"))
        ran.assert_not_called()


class PackTest(unittest.TestCase):
    def test_the_licence_of_the_engine_goes_along(self):
        # By name: a library may have the very same licence.
        name, text = pack._licenses().strip("=\n").split("=" * 80, 1)
        self.assertEqual(name.strip(), "NEAR")
        self.assertTrue(text.strip().startswith((common.ROOT / "LICENSE").read_text(encoding="utf-8").strip()))


def broken_in(document, text):
    """What a document names and does not exist: files that its links open, sections, and near commands."""
    out = []
    prose = re.sub(r"```.*?```", "", text, flags=re.DOTALL)
    for target in re.findall(r"\]\(([^)\s]+)\)", prose):
        if re.match(r"[a-z]+:", target):
            continue
        name, _, section = target.partition("#")
        file = document.parent / name if name else document
        if not file.exists():
            out.append(f"{document.name}: {target}: no such file")
        elif section:
            titles = re.findall(r"^#+ (.+)$", file.read_text(encoding="utf-8"), flags=re.MULTILINE)
            # As GitHub names them.
            if section not in [re.sub(r"[^\w\- ]", "", title.lower()).replace(" ", "-") for title in titles]:
                out.append(f"{document.name}: {target}: no such section")
    known = set(re.search(r"\{([\w,-]+)\}", cli.build_parser().format_usage())[1].split(","))
    for command in re.findall(r"python tools/near\.py ([a-z][a-z-]*)", text):
        if command not in known:
            out.append(f"{document.name}: near has no command '{command}'")
    return out


class DocumentsTest(unittest.TestCase):
    def test_links_and_commands_exist(self):
        documents = [*common.ROOT.glob("*.md"), *(common.ROOT / "docs").glob("*.md")]
        self.assertGreater(len(documents), 5)
        broken = [problem for file in documents for problem in broken_in(file, file.read_text(encoding="utf-8"))]
        self.assertEqual(broken, [])

    def test_what_does_not_exist_is_named(self):
        document = common.ROOT / "README.md"
        broken = broken_in(document, "[a](docs/NADA.md) [b](README.md#nada) [c](https://x.y) `python tools/near.py voar`")
        self.assertEqual(broken, ["README.md: docs/NADA.md: no such file", "README.md: README.md#nada: no such section",
                                  "README.md: near has no command 'voar'"])


if __name__ == "__main__":
    unittest.main()
