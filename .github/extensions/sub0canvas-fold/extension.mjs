// Extension: sub0canvas-fold
// Read-only folding of a workspace source file with Sub0Canvas

import { joinSession } from "@microsoft/copilot-sdk/extension";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { FoldToolError, foldWorkspaceFiles, foldWorkspaceParameters } from "../../../tools/vscode-fold.mjs";

const workspaceRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../..");

await joinSession({
    tools: [
        {
            name: "sub0canvas_fold_workspace",
            description: "Read one or more workspace files as a shared, line-numbered Sub0Canvas folded view. The tool only reads files.",
            parameters: foldWorkspaceParameters,
            handler: async ({ files, level, budget, reveal }) => {
                try {
                    return await foldWorkspaceFiles({
                        workspaceRoot,
                        files,
                        level,
                        budget,
                        reveal,
                    });
                } catch (error) {
                    if (error instanceof FoldToolError) {
                        return { textResultForLlm: `Sub0Canvas fold failed: ${error.message}`, resultType: "failure" };
                    }
                    throw error;
                }
            },
        },
    ],
});
