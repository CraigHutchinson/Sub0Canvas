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

    # Every language the CLI outlines must accept a line-based edit of a plain function between two neighbours; a provider that
    # leaves `wholeLines` unset makes the server refuse every edit in that language.
    EDITABLE = (
        ("code.py", "def f(x):\n    return x\n", "def f(x):\n    return x + 1"),
        ("code.js", "function f(x) {\n  return x;\n}\n", "function f(x) {\n  return x + 1;\n}"),
        ("code.ts", "function f(x: number): number {\n  return x;\n}\n", "function f(x: number): number {\n  return x + 1;\n}"),
        ("code.c", "int f(int x) {\n  return x;\n}\n", "int f(int x) {\n  return x + 1;\n}"),
        ("code.cpp", "int f(int x) {\n  return x;\n}\n", "int f(int x) {\n  return x + 1;\n}"),
        ("Code.cs", "class C {\n    int f(int x) {\n        return x;\n    }\n}\n", "    int f(int x) {\n        return x + 1;\n    }"),
        ("Code.java", "class C {\n    int f(int x) {\n        return x;\n    }\n}\n", "    int f(int x) {\n        return x + 1;\n    }"),
        ("code.go", "package p\n\nfunc f(x int) int {\n\treturn x\n}\n", "func f(x int) int {\n\treturn x + 1\n}"),
        ("code.rs", "fn f(x: i32) -> i32 {\n    x\n}\n", "fn f(x: i32) -> i32 {\n    x + 1\n}"),
        ("code.kt", "fun f(x: Int): Int {\n    return x\n}\n", "fun f(x: Int): Int {\n    return x + 1\n}"),
        ("code.swift", "func f(x: Int) -> Int {\n    return x\n}\n", "func f(x: Int) -> Int {\n    return x + 1\n}"),
    )

    def test_function_edit_preserves_neighbours_in_every_language(self):
        for filename, function, replacement in self.EDITABLE:
            for documented in (False, True):
                with self.subTest(filename=filename, documented=documented):
                    comment = "#" if filename.endswith(".py") else "//"
                    # The blank line keeps this comment a neighbour; a comment directly above the function belongs to it.
                    before = f"{comment} before\n\n"
                    lines = function.split("\n")
                    if documented:   # attach the comment to the function, inside the class when the sample has one
                        at = 1 if lines[0].startswith("class ") else 0
                        indent = lines[at][:len(lines[at]) - len(lines[at].lstrip())]
                        lines.insert(at, f"{indent}{comment} documents f")
                    source = before + "\n".join(lines) + f"\n{comment} after\n"
                    path = self.root / filename
                    path.write_bytes(source.encode())
                    result = self.edit(filename, "f", replacement)
                    self.assertFalse(result.get("isError"), result)
                    text = path.read_bytes().decode()
                    self.assertTrue(text.startswith(f"{comment} before\n\n") and text.endswith(f"{comment} after\n"), text)
                    self.assertIn("x + 1", text)

    def test_csharp_bodyless_members_and_types_are_editable(self):
        source = ("class C\n{\n    [Attr]\n    public static extern void f(int x);\n\n    public int P { get; set; }\n}\n\n"
                  "class D\n{\n    void g() {}\n}\n")
        cases = (("f", "    public static extern void f(long x);"), ("P", "    public long P { get; set; }"),
                 ("D", "class D\n{\n    void h() {}\n}"))
        for target, replacement in cases:
            with self.subTest(target=target):
                path = self.root / "Code.cs"
                path.write_bytes(source.encode())
                result = self.edit(path.name, target, replacement)
                self.assertFalse(result.get("isError"), result)
                text = path.read_bytes().decode()
                self.assertIn(replacement.strip().splitlines()[0].strip(), text)
                self.assertTrue(text.startswith("class C\n{\n"), text)

    def test_cpp_function_stays_editable_when_the_file_has_damage_elsewhere(self):
        path = self.root / "damaged.cpp"
        path.write_bytes(b"#include \"x.h\"\nnamespace N\n{\n    int f(int x)\n    {\n        return x;\n    }\n}\n// after\nvoid g(;\nint h() { return 1; }\n")
        result = self.edit(path.name, "f", "    int f(int x)\n    {\n        return x + 1;\n    }")
        self.assertFalse(result.get("isError"), result)
        text = path.read_bytes().decode()
        self.assertIn("return x + 1;", text)
        self.assertIn("}\n}\n// after\n", text)

    def test_cpp_prototype_on_its_own_line_is_editable(self):
        path = self.root / "code.h"
        path.write_bytes(b"// before\n\nint f(int x);\nint g();\n")
        result = self.edit(path.name, "f", "int f(long x);")
        self.assertFalse(result.get("isError"), result)
        self.assertEqual(path.read_bytes(), b"// before\n\nint f(long x);\nint g();\n")

    def test_ineligible_targets_preserve_source(self):
        cases = [
            ("notes.md", "Repeated", "# A\n## Repeated\nfirst\n# B\n## Repeated\nsecond\n", "Ambiguous"),
            ("notes.md", "Absent", "# Keep\nintact\n", "not found"),
            ("code.cpp", "f", "int f() {return 1;} int g() {return 2;}\n", "complete source lines"),
            ("code.cpp", "f", "int a; int f() {return 2;}\n", "complete source lines"),
            ("code.cpp", "f", "int f() {return 1;} // keep this note\n", "complete source lines"),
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
