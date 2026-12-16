# canvas_batch

## description

Run fold, zoom, grep, ls, read_near, edit, append in order on staged content; validated before publishing. Changes at most one file, then folds only named files.

## param:workspaceRoot

{{> common/workspace-root}}

## param:actor

{{> common/actor}}

## param:returnFold

Also fold the final content.

## param:script

A bounded Python-subset script over the same operations.

## param:ops

Operations; each takes the matching tool's arguments (grep: pattern, regex, maxMatches; read_near: file, line, beforeLines, afterLines; append: position, content).
