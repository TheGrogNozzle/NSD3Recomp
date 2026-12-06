# SPDX-License-Identifier: GPL-3.0-or-later
"""Tests for tools/crash_report.py. Run from tools/: python3 -m unittest test_crash_report"""
import os
import pathlib
import sys
import tempfile
import unittest
import urllib.parse

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import crash_report as cr  # noqa: E402

WINDOWS_CRASH = """release: NSD3Recomp v0.4.18
release: the game was built by this release
version: v0.4.18
controller: Xbox buttons (pad)
loading C:\\Users\\Someone\\Documents\\recompdata\\pack

Crash: invalid memory access (0xc0000005) at 00007FF6 (d3.exe+0xbf0d30)
Call stack (offsets into d3.exe):
  reading address 0000000000000010
  d3.exe+0xbf0d30
  d3.exe+0x123456
"""


class Exits(unittest.TestCase):
    def test_clean_exits_are_not_crashes(self):
        for code in (0, 1, 75):
            self.assertIsNone(cr.describe_exit(code, windows=True))
            self.assertIsNone(cr.describe_exit(code, windows=False))
        self.assertIsNone(cr.describe_exit(130, windows=False))   # Ctrl-C
        self.assertIsNone(cr.describe_exit(137, windows=False))   # killed

    def test_windows_codes(self):
        self.assertEqual(cr.describe_exit(0xC00000FD, windows=True), "stack overflow")
        self.assertIn("fast fail", cr.describe_exit(0xC0000409, windows=True))
        self.assertEqual(cr.describe_exit(-1073741819, windows=True), "invalid memory access")  # signed 0xC0000005
        self.assertEqual(cr.describe_exit(3, windows=True), "abort")
        self.assertIsNone(cr.describe_exit(0xFFFFFFFF, windows=True))   # Stop-Process
        self.assertIsNone(cr.describe_exit(-1, windows=True))

    def test_posix_signals(self):
        self.assertIn("SIGSEGV", cr.describe_exit(139, windows=False))
        self.assertIn("SIGABRT", cr.describe_exit(-6, windows=False))


class Logs(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.log = os.path.join(self.folder.name, "d3.log")

    def tearDown(self):
        self.folder.cleanup()

    def write(self, text):
        pathlib.Path(self.log).write_text(text, encoding="utf-8")

    def test_silent_exit_gets_a_line(self):
        self.write("version: v0.4.18\nloading\n")
        self.assertEqual(cr.main(["--log", self.log, "--code", str(0xC0000409), "--windows"]), 0)
        text = pathlib.Path(self.log).read_text()
        self.assertIn("exit: the game ended with code 0xC0000409 (fast fail", text)

    def test_logged_crash_adds_no_line(self):
        self.write(WINDOWS_CRASH)
        self.assertEqual(cr.main(["--log", self.log, "--code", str(0xC0000005), "--windows"]), 0)
        self.assertNotIn("exit:", pathlib.Path(self.log).read_text())

    def test_odd_exit_is_noted_but_not_a_crash(self):
        self.write("version: v0.4.18\n")
        self.assertEqual(cr.main(["--log", self.log, "--code", "2"]), 1)
        self.assertIn("exit: the game ended with code 2\n", pathlib.Path(self.log).read_text())

    def test_clean_exit_leaves_the_log(self):
        self.write("version: v0.4.18\n")
        self.assertEqual(cr.main(["--log", self.log, "--code", "0"]), 1)
        self.assertEqual(pathlib.Path(self.log).read_text(), "version: v0.4.18\n")

    def test_report_url(self):
        old = os.environ.get("USERPROFILE")
        os.environ["USERPROFILE"] = "C:\\Users\\Someone"
        try:
            url = cr.report_url(WINDOWS_CRASH, 0xC0000005, "invalid memory access", "", windows=True)
        finally:
            if old is None:
                del os.environ["USERPROFILE"]
            else:
                os.environ["USERPROFILE"] = old
        self.assertTrue(url.startswith("https://github.com/loremipsum1077/NSD3Recomp/issues/new?template=bug_report.yml"))
        fields = dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(url).query))
        self.assertEqual(fields["version"], "v0.4.18")
        self.assertTrue(fields["title"].startswith("Crash: invalid memory access"))
        self.assertIn("d3.exe+0xbf0d30", fields["log"])
        self.assertIn("0xc0000005", fields["what"])
        self.assertNotIn("Someone", url)

    def test_crash_after_restart(self):
        text = ("version: v0.4.18\nexit: closing after 5 ms\nversion: v0.4.18\n"
                + "".join(f"line {i}\n" for i in range(150)) + "Crash: invalid memory access at 0x10\n  frame 0\n")
        log = cr.log_excerpt(text)
        self.assertIn("Crash: invalid memory access at 0x10", log)
        self.assertIn("  frame 0", log)

    def test_silent_end_after_restart(self):
        text = ("version: v0.4.18\nexit: closing after 5 ms\n" + "".join(f"line {i}\n" for i in range(150))
                + "\nexit: the game ended with code 0xC0000409 (fast fail)\n")
        log = cr.log_excerpt(text)
        self.assertEqual(log[-1], "exit: the game ended with code 0xC0000409 (fast fail)")
        self.assertIn("line 149", log)

    def test_long_log_is_cut_to_fit(self):
        text = "version: v0.4.18\n" + "".join(f"line {i} " + "x" * 80 + "\n" for i in range(400)) \
            + "Crash: invalid memory access at 0x10\n" + "".join(f"  frame {i}\n" for i in range(48))
        url = cr.report_url(text, 139, "invalid memory access (SIGSEGV)", "", windows=False)
        self.assertLessEqual(len(url), cr.URL_LIMIT)
        log = dict(urllib.parse.parse_qsl(urllib.parse.urlsplit(url).query))["log"]
        self.assertIn("Crash: invalid memory access", log)
        self.assertIn("frame 47", log)


if __name__ == "__main__":
    unittest.main()
