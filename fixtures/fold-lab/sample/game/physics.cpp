// Physics uses geometry to project velocity onto a contact normal.
namespace game {
struct Vec3 { float x, y, z; };
Vec3 project(Vec3 point, Vec3 axis);

Vec3 contactVelocity(Vec3 velocity, Vec3 normal)
{
    return project(velocity, normal);
}
}
