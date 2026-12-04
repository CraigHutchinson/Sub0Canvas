// Shared geometry for physics and rendering.
#include <cmath>

namespace game {
struct Vec3 {
    float x, y, z;
};

float dot(Vec3 a, Vec3 b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

float length(Vec3 value)
{
    return std::sqrt(dot(value, value));
}

Vec3 project(Vec3 point, Vec3 axis)
{
    const float denominator = dot(axis, axis);
    if (denominator == 0) return {};
    const float scale = dot(point, axis) / denominator;
    return {axis.x * scale, axis.y * scale, axis.z * scale};
}
}
