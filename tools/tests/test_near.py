"""Tests for the near command line. Run: python -m unittest discover -s tools/tests"""

import contextlib
import io
import json
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from nearlib import build, check, cli, common, diff, doctor, sim, tidy_cache, toolchain  # noqa: E402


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
        result = common.run([sys.executable, "-c", "import time; time.sleep(30)"], timeout=0.5)
        self.assertTrue(result.timed_out)
        self.assertFalse(result.ok)
        self.assertLess(result.seconds, 10)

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

    def test_unknown_module_must_be_declared(self):
        problems = check.layer_problems("engine/magic/thing.cpp", "")
        self.assertIn("not in tools/nearlib/layers.py", problems[0])

    def test_determinism_rules(self):
        self.assertTrue(check.layer_problems("engine/sim/ai.cpp", "int x = rand();\n"))
        self.assertTrue(check.layer_problems("game/sim/loot.cpp", "std::mt19937 gen;\n"))
        self.assertEqual(check.layer_problems("engine/sim/ai.cpp", "int x = brand();\n"), [])


if __name__ == "__main__":
    unittest.main()
