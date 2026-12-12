# Publishing Sub0Canvas (Alpha) to Open VSX

Target registry: https://open-vsx.org/publish

**Status: parked (2026-12-11).** The `craighutchinson` namespace claim is in progress: [EclipseFdn/open-vsx.org#17109](https://github.com/EclipseFdn/open-vsx.org/issues/17109). Publish once it is granted.

## Prerequisites (Owner / Credentials — Never Stored in Repo)

1. Sign in to https://open-vsx.org/ and claim publisher namespace **`craighutchinson`** (matching `publisher` in `package.json`).
2. Create an Open VSX Personal Access Token (`OVSX_PAT`).
3. Ensure Node.js (`>=20`), `npm`, Python 3 and `vsce` from `@vscode/vsce` are on `PATH`.

## Pre-Release Package & Publish Steps

```bash
cd vscode-extension

# 1. Validate the manifest and extension integration
npm test

# 2. Stage the bundled MCP server and build the pre-release .vsix
npm run package
SUB0CANVAS_TEST_VSIX=sub0canvas-0.1.0-alpha.1.vsix python3 test_manifest.py

# 3. Publish alpha/pre-release draft to Open VSX
npx ovsx publish sub0canvas-0.1.0-alpha.1.vsix --pre-release -p "$OVSX_PAT"
```

*(Standing rule: never commit tokens or run `ovsx publish` automatically without explicit owner credentials.)*
