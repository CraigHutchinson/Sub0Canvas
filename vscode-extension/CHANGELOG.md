# Changelog

## 0.1.0-alpha.1

- Initial alpha/draft Open VSX package for `sub0canvas`.
- Added commands: `sub0canvas.foldActiveFile`, `sub0canvas.foldFolder`, `sub0canvas.checkCli`.
- Added configuration properties: `executablePath`, `defaultLevel`, `defaultBudget`.
- The CLI is taken from `executablePath`, `SUB0CANVAS_EXE` or an absolute `PATH` entry, never from the workspace folder.
