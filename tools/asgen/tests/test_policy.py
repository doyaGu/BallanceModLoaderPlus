from __future__ import annotations

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))

from asgen.policy import SurfacePolicy


class SurfacePolicyTest(unittest.TestCase):
    def test_omits_cimgui_wrappers_for_variadic_functions(self):
        decision = SurfacePolicy().classify({
            "namespace": "ImGui",
            "funcname": "BulletText",
            "cimguiname": "igBulletText0",
            "args": "(const char* fmt)",
            "argsoriginal": "(const char* fmt,...)",
        })

        self.assertEqual(decision.reason, "varargs")

    def test_accepts_an_ordinary_string_argument(self):
        decision = SurfacePolicy().classify({
            "namespace": "ImGui",
            "funcname": "Button",
            "cimguiname": "igButton",
            "args": "(const char* label,ImVec2 size)",
            "argsoriginal": "(const char* label,ImVec2 size=ImVec2(0,0))",
        })

        self.assertTrue(decision.allowed)
