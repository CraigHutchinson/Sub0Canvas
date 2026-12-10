#include <string>

/** A documented template. */
template <typename T,
          typename U = int>
class Box
{
public:
    Box() = default;
    explicit Box(T value)
        : value_(value),
          other_{}
    {
    }

    [[nodiscard]] const T& value() const noexcept { return value_; }
    Box& operator+=(const Box& rhs);

protected:
    virtual ~Box() = default;

private:
    T value_{};
    U other_{};
};

enum class Mode : char {
    on = '{',
    off = '}',
};

// Braces in text must not close a body.
const char* raw = R"x(
} } namespace not_real {
)x";

std::string braces(
    int first,   // {
    int second)  /* } */
{
    auto pick = [&](int n) {
        return n > 0 ? "{" : "}";
    };
#if 0
    }
#endif
    return pick(first + second);
}
int
split_return_type()
{ return 0; }
