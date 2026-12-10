namespace alias_target {}
namespace al = alias_target;
using namespace al;

namespace outer {

namespace inner {

int nested() { return 1; }

}  // namespace inner


namespace a::b::c {
struct Deep {
    int value = 0;
};
}  // namespace a::b::c

inline namespace v2 {
void versioned();
}

namespace {

constexpr int hidden = 3;

int helper(int x)
{
    return x + hidden;
}

}  // namespace

}  // namespace outer

extern "C" {

void c_entry(void);

}

namespace outer {
void reopened() {}
}
