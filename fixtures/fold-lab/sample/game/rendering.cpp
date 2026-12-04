// Rendering uses the same geometry to measure camera distance.
namespace game {
struct Vec3 { float x, y, z; };
float length(Vec3 value);

float cameraDistance(Vec3 offset)
{
    return length(offset);
}
}
