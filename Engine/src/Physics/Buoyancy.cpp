#include "Physics/Buoyancy.h"

#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/PhysicsWorld.h"

#include <algorithm>

namespace mh
{

bool floatBody(
    PhysicsWorld& physics,
    Collider& collider,
    const vector3& center,
    float radius,
    float halfHeight,
    float dt,
    const BuoyancyLiquid& liquid)
{
    if (!liquid.level)
    {
        return false;
    }
    constexpr float kPi = 3.14159265358979f;
    // The waterline round the body, at four points.
    const float reach = radius + liquid.margin;
    const float ring[4][2] = {{1.f, 0.f}, {-1.f, 0.f}, {0.f, 1.f}, {0.f, -1.f}};
    const float bottom = center.y - halfHeight;
    const float top = center.y + halfHeight;
    float level = 0.f;
    int wet = 0;
    vector3 stream;
    for (const auto& side : ring)
    {
        const float x = center.x + side[0] * reach;
        const float z = center.z + side[1] * reach;
        float surface = 0.f;
        if (!liquid.level(x, z, surface) || surface <= bottom)
        {
            continue;
        }
        level += surface;
        if (liquid.stream)
        {
            stream += liquid.stream({x, std::min(surface - 0.5f * liquid.margin, center.y), z});
        }
        ++wet;
    }
    if (wet == 0)
    {
        return false;
    }
    level /= static_cast<float>(wet);
    stream = stream * (1.f / static_cast<float>(wet));
    // How much of the body is under: all of the sides that are wet, by how high.
    const float under =
        std::clamp((level - bottom) / std::max(top - bottom, 1.0e-3f), 0.f, 1.f) * static_cast<float>(wet) / 4.f;
    if (under <= 0.f)
    {
        return false;
    }
    vector3 linear;
    vector3 angular;
    if (!physics.tryGetBodyVelocity(collider, linear, angular))
    {
        return false;
    }
    // The body's density: its mass over its volume, or water's with no mass set.
    float bodyDensity = 1000.f;
    if (collider.hasMassOverride())
    {
        float bodyVolume = 0.f;
        switch (collider.shape())
        {
        case ColliderShape::Sphere:
            bodyVolume = 4.f / 3.f * kPi * collider.radius() * collider.radius() * collider.radius();
            break;
        case ColliderShape::Capsule:
        {
            const float r = collider.radius();
            bodyVolume = kPi * r * r * std::max(collider.height() - 2.f * r, 0.f) + 4.f / 3.f * kPi * r * r * r;
            break;
        }
        default:
            bodyVolume = 8.f * collider.halfExtents().x * collider.halfExtents().y * collider.halfExtents().z;
            break;
        }
        if (bodyVolume > 1.0e-6f)
        {
            bodyDensity = std::max(collider.massOverride() / bodyVolume, 1.f);
        }
    }
    linear = linear - liquid.gravity * (liquid.density / bodyDensity * under * dt);
    // A body a third under is already held by the liquid nearly as much as one all under:
    // without that it bobs for a long time.
    const float take = std::min(1.f, liquid.drag * std::min(1.f, 3.f * under) * dt);
    linear = linear + (stream - linear) * take;
    angular = angular * (1.f - take);
    physics.setBodyVelocity(collider, linear, angular);
    return true;
}

} // namespace mh
