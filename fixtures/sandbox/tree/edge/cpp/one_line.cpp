#include "foo.h"
#include "bar.h"

namespace n { struct P { int x; void go() {} void stop() {} }; }

enum Colour { red, green, blue };
using Alias = int;
typedef int Old;
namespace shortcut = n;

class Q { public: int a(); int b() { return 1; } int c; };

struct Outer { struct Inner { void deep() {} }; };

struct Span {
    int first = 0, last = 0;
};
