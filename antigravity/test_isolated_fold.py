"""Exercise isolated live and staged views against disposable source files."""

import tempfile
import unittest
from pathlib import Path

from test_sub0canvas_mcp import McpClient


class TestIsolatedFold(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.client = McpClient()
        self.addCleanup(self.client.close)

    def call(self, name, **arguments):
        return self.client.call("tools/call", {"name": name, "arguments": {
            "workspaceRoot": str(self.root), **arguments,
        }})["result"]

    def test_exact_sections_hide_unrelated_source(self):
        (self.root / "notes.md").write_bytes(b"private preamble\r\n# Parent\r\n## Visible\r\nhello\r\n# Hidden\r\nprivate tail")
        (self.root / "code.py").write_text("def concealed():\n    return 'private'\n", encoding="utf-8")
        result = self.call("canvas_fold", files=["notes.md", "code.py"], open=["notes.md#Parent/Visible"], isolated=True)
        self.assertFalse(result.get("isError"), result)
        content = result["structuredContent"]
        self.assertEqual(content["rendered"],
                         "=== notes.md ===\n1-2| ... (2 lines folded)\n    3| ## Visible\n    4| hello\n"
                         "5-6| ... (2 lines folded)\n=== code.py ===\n1-2| ... (2 lines folded)\n")
        self.assertFalse(content["truncated"])

    def test_utf8_budget_and_zero_budget(self):
        (self.root / "code.py").write_text("def chosen():\n    return 'éééé'\n", encoding="utf-8")
        for budget in (0, 24):
            with self.subTest(budget=budget):
                response = self.call("canvas_fold", files=["code.py"], open=["chosen"], isolated=True, budget=budget)
                self.assertFalse(response.get("isError"), response)
                view = response["structuredContent"]
                self.assertTrue(view["truncated"])
                expected = ""   # even the folded outline does not fit
                self.assertEqual(view["rendered"], expected)
                self.assertEqual(view["bytes"], len(expected.encode("utf-8")))

    def test_a_section_is_shown_whole_or_stays_folded(self):
        (self.root / "code.py").write_text(
            "def big():\n" + "    x = 1\n" * 20 + "def small():\n    return 2\n", encoding="utf-8")
        view = self.call("canvas_fold", files=["code.py"], open=["big", "small"], isolated=True, budget=120)["structuredContent"]
        self.assertTrue(view["truncated"])
        self.assertEqual(view["rendered"], "1-21| ... (21 lines folded)\n   22| def small():\n   23|     return 2\n")

    def test_a_path_past_the_name_limit_can_still_be_edited(self):
        folder = self.root.joinpath(*(["d" * 60] * 4))
        folder.mkdir(parents=True)
        (folder / "code.py").write_text("def chosen():\n    return 1\n", encoding="utf-8")
        result = self.call("canvas_edit_section", file="/".join(["d" * 60] * 4) + "/code.py", target="chosen",
                           content="def chosen():\n    return 2\n", actor="a")
        self.assertFalse(result.get("isError"), result)
        self.assertIn("return 2", (folder / "code.py").read_text(encoding="utf-8"))

    def test_invalid_selection_and_unsupported_options(self):
        (self.root / "code.py").write_text("def chosen():\n    return 1\n", encoding="utf-8")
        (self.root / "other.py").write_text("def chosen():\n    return 2\n", encoding="utf-8")
        for overrides in ({"open": ["other.py#chosen"]}, {"open": ["chosen"], "files": ["code.py", "other.py"]},
                          {"open": ["missing"]}, {"open": ["code.py#"]}, {"open": []}, {"dir": "."},
                          {"reveal": "1-2"}, {"isolated": "true"}):
            with self.subTest(overrides=overrides):
                response = self.call("canvas_fold", **{"files": ["code.py"], "open": ["chosen"], "isolated": True, **overrides})
                self.assertTrue(response.get("isError"), response)

    def test_another_level_is_served_as_context_instead_of_failing(self):
        (self.root / "code.py").write_text("def chosen():\n    return 1\n", encoding="utf-8")
        response = self.call("canvas_fold", files=["code.py"], open=["chosen"], isolated=True, level="full")
        self.assertFalse(response.get("isError"), response)
        self.assertEqual(response["structuredContent"]["level"], "context")

    def test_ambiguous_and_shared_line_targets_are_rejected(self):
        (self.root / "notes.md").write_text("# Parent A\n## Duplicate\nleft\n# Parent B\n## Duplicate\nright\n", encoding="utf-8")
        (self.root / "code.cpp").write_text("int first() { return 1; } int second() { return 2; }\n", encoding="utf-8")
        for file, target, error in (("notes.md", "Duplicate", "Ambiguous"), ("code.cpp", "first", "complete source lines")):
            with self.subTest(file=file):
                response = self.call("canvas_fold", files=[file], open=[target], isolated=True)
                self.assertTrue(response.get("isError"), response)
                self.assertIn(error, response["content"][0]["text"])

    def test_staged_markdown_selection_tracks_edit(self):
        path = self.root / "notes.md"
        original = b"# Old\noriginal\n# Other\nuntouched\n"
        path.write_bytes(original)
        result = self.call("canvas_batch", actor="isolated-test", ops=[
            {"op": "edit", "file": path.name, "target": "Old", "content": "# New\nreplacement"},
            {"op": "fold", "files": [path.name], "open": ["New"], "isolated": True},
        ])
        self.assertFalse(result.get("isError"), result)
        self.assertIn("    2| replacement", str(result))
        self.assertNotIn("    2| original", str(result))
        self.assertEqual(path.read_bytes(), b"# New\nreplacement\n# Other\nuntouched\n")

        result = self.call("canvas_batch", actor="isolated-test", ops=[
            {"op": "edit", "file": path.name, "target": "New", "content": "# Later\nreplacement"},
            {"op": "fold", "files": [path.name], "open": ["New"], "isolated": True},
        ])
        self.assertTrue(result.get("isError"), result)
        self.assertEqual(path.read_bytes(), b"# New\nreplacement\n# Other\nuntouched\n")

    def test_wildcard_cross_file_open_expands_and_rejects_missing(self):
        (self.root / "design.md").write_text("# Overview\nintro\n## helper\nSpec note.\n", encoding="utf-8")
        (self.root / "code.py").write_text("def other():\n    return 0\n\ndef helper():\n    return 42\n", encoding="utf-8")
        res = self.call("canvas_fold", files=["design.md", "code.py"], open=["*#helper"], isolated=True, actor="wild")
        self.assertFalse(res.get("isError"), res)
        rendered = res["structuredContent"]["rendered"]
        self.assertIn("Spec note.", rendered)
        self.assertIn("return 42", rendered)
        self.assertNotIn("return 0", rendered)
        # Only code section claimed, read-only design.md excluded
        claims = res["structuredContent"]["activeClaims"]
        self.assertEqual([(c["file"], c["target"], c["actor"]) for c in claims], [("code.py", "helper", "wild")])

        missing = self.call("canvas_fold", files=["design.md", "code.py"], open=["*#nonexistent"], isolated=True)
        self.assertTrue(missing.get("isError"), missing)


if __name__ == "__main__":
    unittest.main()
