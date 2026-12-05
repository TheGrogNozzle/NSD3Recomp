# SPDX-License-Identifier: GPL-3.0-or-later
import unittest

from run_dedicated_probe import PASSED, STARTED, passes


class DedicatedProbeResultTest(unittest.TestCase):
    def test_requires_both_markers_in_order(self):
        self.assertTrue(passes(0, f"{STARTED}\nother\n{PASSED}\n"))
        self.assertFalse(passes(0, f"{PASSED}\n{STARTED}\n"))
        self.assertFalse(passes(0, PASSED))
        self.assertFalse(passes(0, f"{STARTED}\nx{PASSED}\n"))

    def test_requires_successful_exit(self):
        self.assertFalse(passes(1, f"{STARTED}\n{PASSED}\n"))
        self.assertFalse(passes(-6, f"{STARTED}\n{PASSED}\n"))
