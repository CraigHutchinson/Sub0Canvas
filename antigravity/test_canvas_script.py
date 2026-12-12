"""Test the restricted canvas_batch script evaluator independently of MCP."""

import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent / "bin"))
from canvas_script import CanvasScriptError, evaluate_script


class TestCanvasScript(unittest.TestCase):
    def test_search_loop_and_edit_callbacks(self):
        calls = []

        def grep(pattern, files):
            self.assertEqual(pattern, "TODO")
            self.assertEqual(files, ["workers.py"])
            return [{"symbol": "first"}, {"symbol": "second"}]

        def edit(file, target, lines):
            calls.append((file, target, lines))

        steps = evaluate_script(
            "hits = grep('TODO', files=['workers.py'])\n"
            "for idx, hit in enumerate(hits, 1):\n"
            "    name = hit['symbol']\n"
            "    edit('workers.py', name, lines=[f'def {name}():', f'    return {idx * 10}'])",
            {"grep": grep, "edit": edit},
        )
        self.assertGreater(steps, 0)
        self.assertEqual(calls, [
            ("workers.py", "first", ["def first():", "    return 10"]),
            ("workers.py", "second", ["def second():", "    return 20"]),
        ])

    def test_rejects_disallowed_operations(self):
        for script in (
            "import os",
            "open('example.txt')",
            "x = ''.__class__",
            "[].__getattribute__('append')",
            "def f():\n    pass",
        ):
            with self.subTest(script=script), self.assertRaises(CanvasScriptError):
                evaluate_script(script, {})

    def test_bounds_native_operations_and_iterations(self):
        for script in (
            "value = 'x' * 1000000000",
            "value = range(1000000000)",
            "value = [i for i in range(65)]",
            "for i in range(65):\n    x = i",
            "value = ('x' * 1000).replace('x', 'z' * 1000)",
            "value = ('x' * 1000).join(['a'] * 1000)",
            "value = []; value.append(value)",
            "for i in range(64):\n    x = i + 1",
            "for i in range(33):\n    ping()",
        ):
            with self.subTest(script=script), self.assertRaises(CanvasScriptError):
                evaluate_script(script, {"ping": lambda: None})

    def test_callback_results_are_bounded(self):
        with self.assertRaises(CanvasScriptError):
            evaluate_script("x = fold()", {"fold": lambda: "x" * (512 * 1024 + 1)})


if __name__ == "__main__":
    unittest.main()
