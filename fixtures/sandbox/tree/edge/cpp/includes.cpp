// A file header, then a gap.

// A second comment block, directly above the first include group.
#include "includes.hpp"

#include <algorithm>
#include <map>
#include <string>

// Platform headers, behind a condition.
#if defined(_WIN32)
#  include <windows.h>
#else

#  include <unistd.h>
#endif


#include <vector>   // a straggler after two blank lines
#define SANDBOX_TWICE(x) \
    ((x) * 2)

#include "last.hpp"
int first_function() { return SANDBOX_TWICE(1); }
