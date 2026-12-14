"""Check MCP section writes against a real CLI and disposable sources."""

import json
import tempfile
import unittest
from pathlib import Path

from test_sub0canvas_mcp import McpClient


class TestSectionSpans(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.client = McpClient()
        self.addCleanup(self.client.close)

    def edit(self, file, target, content):
        return self.client.call("tools/call", {"name": "canvas_edit_section", "arguments": {
            "workspaceRoot": str(self.root), "file": file, "target": target, "content": content,
            "actor": "span-test", "returnFold": False,
        }})["result"]

    def test_markdown_nested_and_staged(self):
        path = self.root / "notes.md"
        path.write_bytes(b"intro\r\n# Parent\r\n## Old\r\nbody\r\n# Neighbor\r\ntail")
        result = self.client.call("tools/call", {"name": "canvas_edit_section", "arguments": {
            "workspaceRoot": str(self.root), "returnFold": False, "edits": [
                {"file": path.name, "target": "Parent/Old", "content": "## New\r\nplaceholder"},
                {"file": path.name, "target": "Parent/New", "content": "## New\r\nupdated"},
            ],
        }})["result"]
        self.assertFalse(result.get("isError"), result)
        self.assertEqual(path.read_bytes(), b"intro\r\n# Parent\r\n## New\r\nupdated\r\n# Neighbor\r\ntail")

    def test_heading_with_signature_or_markup_matches_its_leading_identifier(self):
        path = self.root / "spec.md"
        path.write_bytes(b"# Spec\n## normalize_records(raw)\nold\n## `compute_stats` (records)\nold\n## Other\ntail\n")
        for target, heading in (("normalize_records", "## normalize_records(raw)"), ("compute_stats", "## `compute_stats` (records)")):
            result = self.edit(path.name, target, heading + "\nnew")
            self.assertFalse(result.get("isError"), result)
        self.assertEqual(path.read_bytes(), b"# Spec\n## normalize_records(raw)\nnew\n## `compute_stats` (records)\nnew\n## Other\ntail\n")

    def test_leading_identifier_that_matches_two_headings_is_ambiguous(self):
        path = self.root / "spec.md"
        path.write_bytes(b"## price(a)\nx\n## price(b)\ny\n")
        result = self.edit(path.name, "price", "## price(a)\nz")
        self.assertTrue(result.get("isError"), result)
        self.assertIn("Ambiguous", result["content"][0]["text"])

    def test_model_facing_tool_surface_stays_small(self):
        tools = self.client.call("tools/list", {})["result"]["tools"]
        chars = sum(len(json.dumps({k: t[k] for k in ("name", "description", "inputSchema")}, separators=(",", ":"))) for t in tools)
        self.assertLess(chars, 5200, "tool schemas are resent with every model request; keep them lean")

    def test_cpp_function_preserves_surroundings(self):
        path = self.root / "code.cpp"
        path.write_bytes(b"namespace N {\r\nint f() { return 1; }\r\n}\r\nint keep = 2;")
        result = self.edit(path.name, "N::f", "int f() { return 3; }")
        self.assertFalse(result.get("isError"), result)
        self.assertEqual(path.read_bytes(), b"namespace N {\r\nint f() { return 3; }\r\n}\r\nint keep = 2;")

    def test_javascript_function_preserves_surroundings(self):
        path = self.root / "code.js"
        path.write_bytes(b"const before = 1;\nfunction f(x) {\n  return x;\n}\nconst keep = 2;\n")
        result = self.edit(path.name, "f", "function f(x) {\n  return x + 1;\n}")
        self.assertFalse(result.get("isError"), result)
        self.assertEqual(path.read_bytes(), b"const before = 1;\nfunction f(x) {\n  return x + 1;\n}\nconst keep = 2;\n")

    def test_ineligible_targets_preserve_source(self):
        cases = [
            ("notes.md", "Repeated", "# A\n## Repeated\nfirst\n# B\n## Repeated\nsecond\n", "Ambiguous"),
            ("notes.md", "Absent", "# Keep\nintact\n", "not found"),
            ("code.cpp", "f", "int f() {return 1;} int g() {return 2;}\n", "complete source lines"),
            ("code.cpp", "f", "int a; int f() {return 2;}\n", "complete source lines"),
            ("code.cpp", "f", "int f() {return 1;} // keep this note\n", "complete source lines"),
            ("code.cpp", "f", "int f();\n", "complete source lines"),
            ("code.js", "f", "function f() {return 1;} const a = 2;\n", "complete source lines"),
            ("code.py", "f", "def f(): pass\ndef f(): pass\n", "Ambiguous"),
            ("code.py", "f", "def f(): return 'é'  # retained comment\n", "complete source lines"),
            ("notes.md", "Keep", "# Keep\n" + "x" * (256 * 1024), "256 KiB"),
        ]
        for filename, target, source, reason in cases:
            with self.subTest(filename=filename, reason=reason):
                path = self.root / filename
                data = source.encode("utf-8")
                path.write_bytes(data)
                result = self.edit(filename, target, "replacement")
                self.assertTrue(result.get("isError"), result)
                self.assertIn(reason, result["content"][0]["text"])
                self.assertEqual(path.read_bytes(), data)


if __name__ == "__main__":
    unittest.main()
