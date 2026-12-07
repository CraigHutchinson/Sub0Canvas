// Import before running git. A git hook, or a tool run from one, exports these, and they win over `-C`: a scratch repository's writes would then land in
// the hook's repository. The same list as `app::runGit` (app/git_source.cpp); this process and its children lose them.
for (const name of ['GIT_DIR', 'GIT_WORK_TREE', 'GIT_INDEX_FILE', 'GIT_PREFIX', 'GIT_COMMON_DIR', 'GIT_OBJECT_DIRECTORY', 'GIT_NAMESPACE',
    'GIT_ALTERNATE_OBJECT_DIRECTORIES']) delete process.env[name];
