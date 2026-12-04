// Extension: sub0canvas-fold
// Read-only folding of a workspace source file with Sub0Canvas

import { joinSession } from "@microsoft/copilot-sdk/extension";
import { dirname, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { FoldToolError, foldWorkspaceFiles } from "../../../tools/vscode-fold.mjs";

const workspaceRoot = resolve(dirname(fileURLToPath(import.meta.url)), "../../..");

await joinSession({
    tools: {
        definitions: [
            {
                name: "sub0canvas_fold_workspace",
                description: "Read one or more workspace files as a shared, line-numbered Sub0Canvas folded view. Use this to get bounded context from source without changing files. Every path must be workspace-relative; the tool only reads files and returns a folded view.",
                parameters: {
                    type: "object",
                    properties: {
                        files: {
                            type: "array",
                            minItems: 1,
                            maxItems: 16,
                            items: { type: "string" },
                            description: "One to 16 workspace-relative source paths, in the order to show them.",
                        },
                        level: {
                            type: "string",
                            enum: ["line", "names", "context", "declarations", "full"],
                            description: "Detail level; context is the default and shows signatures/headings.",
                        },
                        budget: {
                            type: "integer",
                            minimum: 0,
                            maximum: 65536,
                            description: "Maximum rendered source bytes (default 16000).",
                        },
                        reveal: {
                            type: "string",
                            pattern: "^[0-9]{1,7}-[0-9]{1,7}$",
                            description: "Optional source line range to reveal, for example 12-24.",
                        },
                    },
                    required: ["files"],
                    additionalProperties: false,
                },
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
    },
});
