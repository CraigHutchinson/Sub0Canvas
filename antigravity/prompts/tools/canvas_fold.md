# canvas_fold

## description

Always pass open: files=[spec,code], open=['*#Name'], isolated=true returns the Name section of every file in one call (an outline-only call, without open, costs an extra request).

## param:workspaceRoot

{{> common/workspace-root}}

## param:files

Paths under the workspace (or use dir).

## param:dir

Directory under the workspace (instead of files).

## param:level

{{> common/level}}

## param:budget

Output bytes.

## param:reveal

Line range in the first file, e.g. '12-40'.

## param:open

Sections to expand: 'file#Name', or '*#Name' in every file that has it.

## param:isolated

Show only the open sections (needs files and open).

## param:actor

Your id; claims the open sections.
