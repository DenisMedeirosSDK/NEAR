"""Tests for the near command line. Run: python -m unittest discover -s tools/tests"""

import contextlib
import io
import json
import sys
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from nearlib import cli, common, doctor, toolchain  # noqa: E402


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


class RunTest(unittest.TestCase):
    def test_timeout_is_a_failure(self):
        result = common.run([sys.executable, "-c", "import time; time.sleep(30)"], timeout=0.5)
        self.assertTrue(result.timed_out)
        self.assertFalse(result.ok)
        self.assertLess(result.seconds, 10)

    def test_unknown_program_explains_the_fix(self):
        with self.assertRaisesRegex(common.NearError, "doctor"):
            common.run(["surely-not-installed"])


if __name__ == "__main__":
    unittest.main()
