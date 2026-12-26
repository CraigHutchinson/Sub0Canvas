// The one list behind tools/git-env.mjs, which ES modules import; a CommonJS tool requires this file.
'use strict';
for (const name of ['GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE', 'GIT_PREFIX', 'GIT_COMMON_DIR', 'GIT_OBJECT_DIRECTORY', 'GIT_NAMESPACE',
    'GIT_ALTERNATE_OBJECT_DIRECTORIES']) delete process.env[name];
