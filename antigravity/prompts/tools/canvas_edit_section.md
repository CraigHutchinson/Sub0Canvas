# canvas_edit_section

## description

Replace one symbol or section atomically (syntax-checked, claim-checked); returns a receipt.

## param:workspaceRoot

{{> common/workspace-root}}

## param:file

Path under the workspace.

## param:target

Function, Class.method or heading to replace.

## param:content

Complete replacement, including the signature.

## param:lines

Instead of content: the lines.

## param:actor

{{> common/actor}}

## param:keepClaim

Keep your claim after the edit.

## param:returnFold

Also return a re-fold.

## param:edits

Several edits atomically: {file, target, content|lines}.
