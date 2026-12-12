#!/usr/bin/env python3
"""Model-free manifest & package validation for the Open VSX alpha extension."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

EXT_DIR = Path(__file__).resolve().parent


class TestOpenVsxPackage(unittest.TestCase):
    @unittest.skipUnless(os.environ.get("SUB0CANVAS_TEST_VSIX"), "set SUB0CANVAS_TEST_VSIX to verify a built archive")
    def test_vsix_includes_shared_mcp_runtime(self) -> None:
        repo = EXT_DIR.parent
        with zipfile.ZipFile(os.environ["SUB0CANVAS_TEST_VSIX"]) as archive:
            for name in ("bin/sub0canvas_mcp.py", "bin/canvas_script.py", "skills/sub0canvas-folding/SKILL.md"):
                self.assertEqual(archive.read(f"extension/{name}"), (repo / "antigravity" / name).read_bytes())
            self.assertIn("extension/extension.js", archive.namelist())
            self.assertTrue(any(name.lower().startswith("extension/license") for name in archive.namelist()))
            self.assertNotIn("extension/test_extension.js", archive.namelist())

    def test_staged_package_includes_shared_mcp_runtime(self) -> None:
        repo = EXT_DIR.parent
        with tempfile.TemporaryDirectory() as tmp:
            subprocess.run([sys.executable, str(repo / "tools/stage-mcp-plugin.py"), "vscode", tmp], check=True)
            staged = Path(tmp)
            for name in ("bin/sub0canvas_mcp.py", "bin/canvas_script.py", "skills/sub0canvas-folding/SKILL.md"):
                self.assertEqual((staged / name).read_bytes(), (repo / "antigravity" / name).read_bytes())
            self.assertEqual((staged / "LICENSE").read_bytes(), (repo / "LICENSE.md").read_bytes())
            self.assertFalse((staged / "test_extension.js").exists())

    def test_required_files_exist(self) -> None:
        for name in ("package.json", "extension.js", "README.md", "CHANGELOG.md", "LICENSE", ".vscodeignore", "PUBLISH_OPENVSX.md"):
            self.assertTrue((EXT_DIR / name).is_file(), f"Missing required file: {name}")

    def test_manifest_fields(self) -> None:
        pkg = json.loads((EXT_DIR / "package.json").read_text(encoding="utf-8"))
        for key in ("name", "displayName", "description", "version", "publisher", "license", "engines", "repository", "main", "contributes"):
            self.assertIn(key, pkg, f"Missing package.json key: {key}")

        self.assertRegex(pkg["name"], r"^[a-z0-9-]+$")
        self.assertRegex(pkg["publisher"], r"^[a-z0-9-]+$")
        self.assertRegex(pkg["version"], r"^\d+\.\d+\.\d+(-[a-z0-9.]+)?$")
        self.assertEqual(pkg["license"], "MIT")
        self.assertIn("vscode", pkg["engines"])
        self.assertTrue((EXT_DIR / pkg["main"]).is_file())

        icon = EXT_DIR / pkg["icon"]
        self.assertTrue(icon.is_file(), "icon must exist")
        self.assertEqual(icon.read_bytes()[:8], b"\x89PNG\r\n\x1a\n", "Open VSX and the Marketplace accept a PNG icon only")
        branding = EXT_DIR.parent / "docs" / "branding"
        for name in ("icon.png", "banner.webp"):
            self.assertEqual(
                (EXT_DIR / "images" / name).read_bytes(),
                (branding / name).read_bytes(),
                f"images/{name} must stay a byte copy of docs/branding/{name}",
            )
        self.assertEqual(pkg["repository"].get("directory"), "vscode-extension", "README image links resolve against this folder")

        cmds = {c["command"] for c in pkg["contributes"]["commands"]}
        self.assertEqual(
            cmds,
            {"sub0canvas.foldActiveFile", "sub0canvas.foldFolder", "sub0canvas.checkCli"},
        )
        js = (EXT_DIR / "extension.js").read_text(encoding="utf-8")
        for cmd in cmds:
            self.assertIn(cmd, js, f"Command {cmd} missing in extension.js")


if __name__ == "__main__":
    unittest.main(verbosity=2)
