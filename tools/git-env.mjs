// Import before running git. A git hook, or a tool run from one, exports these, and they win over `-C`: a scratch repository's writes would then land in
// the hook's repository. The same list as `app::runGit` (app/git_source.cpp); this process and its children lose them.
import './git-env.js';
