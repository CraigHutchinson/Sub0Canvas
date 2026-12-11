# Publishing Sub0Canvas (Alpha) to Open VSX

Target registry: https://open-vsx.org/publish

## Prerequisites (Owner / Credentials — Never Stored in Repo)

1. Sign in to https://open-vsx.org/ and claim publisher namespace **`craighutchinson`** (matching `publisher` in `package.json`).
2. Create an Open VSX Personal Access Token (`OVSX_PAT`).
3. Ensure Node.js (`>=20`) and `npm` are available on the release machine.

## Pre-Release Package & Publish Steps

```bash
cd vscode-extension

# 1. Validate manifest and required Open VSX files
python3 test_manifest.py

# 2. Build the pre-release .vsix (install @vscode/vsce or use npx)
npx @vscode/vsce package --pre-release
# Inspect generated sub0canvas-0.1.0-alpha.1.vsix contents if desired:
# unzip -l sub0canvas-*.vsix

# 3. Publish alpha/pre-release draft to Open VSX
npx ovsx publish --pre-release -p "$OVSX_PAT"
```

*(Standing rule: never commit tokens or run `ovsx publish` automatically without explicit owner credentials.)*
