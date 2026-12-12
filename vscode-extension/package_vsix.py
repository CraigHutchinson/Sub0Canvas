"""Build the pre-release VSIX in a temporary staging directory."""

import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


EXTENSION = Path(__file__).resolve().parent


if __name__ == "__main__":
    with tempfile.TemporaryDirectory(prefix="sub0canvas-vsix-") as staging:
        subprocess.run([
            sys.executable, str(EXTENSION.parent / "tools/stage-mcp-plugin.py"), "vscode", staging,
        ], check=True)
        vsce = shutil.which("vsce")
        if not vsce:
            sys.exit("VSIX packaging requires a local @vscode/vsce installation with vsce on PATH.")
        sys.exit(subprocess.call([
            vsce, "package", "--pre-release", "--no-dependencies", "--out", str(EXTENSION),
        ], cwd=staging))
