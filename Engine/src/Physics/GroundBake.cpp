#include "Physics/GroundBake.h"

#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"

#include <algorithm>

namespace mh
{

bool moverCapsule(const Node& node, float& radius, float& halfHeight, vector3& offset)
{
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (const CharacterController* character = object->asCharacterController())
        {
            radius = character->radius();
            halfHeight = std::max(character->height() * 0.5f, character->radius());
            offset = {};
            return true;
        }
        if (const Collider* collider = object->asCollider())
        {
            if (collider->isTrigger() || collider->motionType() == MotionType::Static)
            {
                continue;
            }
            offset = collider->center();
            switch (collider->shape())
            {
            case ColliderShape::Sphere:
                radius = collider->radius();
                halfHeight = collider->radius();
                break;
            case ColliderShape::Capsule:
                radius = collider->radius();
                halfHeight = std::max(collider->height() * 0.5f, collider->radius());
                break;
            default:
                radius = std::max(collider->halfExtents().x, collider->halfExtents().z);
                halfHeight = collider->halfExtents().y;
                break;
            }
            return true;
        }
    }
    return false;
}

int bakeGroundHeights(
    PhysicsWorld& physics,
    const vector3& low,
    const vector3& high,
    float cell,
    int width,
    int depth,
    std::vector<float>& heights)
{
    heights.assign(static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(depth, 0)), low.y);
    return bakeGroundHeightsRegion(physics, low, high, cell, width, depth, 0, 0, width - 1, depth - 1, heights);
}

int bakeGroundHeightsRegion(
    PhysicsWorld& physics,
    const vector3& low,
    const vector3& high,
    float cell,
    int width,
    int depth,
    int x0,
    int z0,
    int x1,
    int z1,
    std::vector<float>& heights)
{
    if (width <= 0 || depth <= 0 ||
        heights.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(depth))
    {
        return 0;
    }
    x0 = std::max(x0, 0);
    z0 = std::max(z0, 0);
    x1 = std::min(x1, width - 1);
    z1 = std::min(z1, depth - 1);
    int hits = 0;
    const float reach = high.y - low.y;
    const vector3 down{0.f, -1.f, 0.f};
    const float quarter[2] = {0.25f, 0.75f};
    for (int z = z0; z <= z1; ++z)
    {
        for (int x = x0; x <= x1; ++x)
        {
            float tallest = low.y;
            for (int sample = 0; sample < 4; ++sample)
            {
                vector3 origin{
                    low.x + (static_cast<float>(x) + quarter[sample & 1]) * cell,
                    high.y,
                    low.z + (static_cast<float>(z) + quarter[sample >> 1]) * cell};
                float remaining = reach;
                // What moves is not ground. The first one found is left out of the cast, which is
                // right even where it stands sunk in the ground; past a second one the ray
                // goes on from under it.
                const Node* ignored = nullptr;
                for (int attempt = 0; attempt < 6 && remaining > 0.f; ++attempt)
                {
                    PhysicsHit hit;
                    if (!physics.raycast(origin, down, remaining, hit, kLayerAll, ignored, true) || !hit.hit)
                    {
                        break;
                    }
                    float radius = 0.f;
                    float halfHeight = 0.f;
                    vector3 offset;
                    if (hit.node && moverCapsule(*hit.node, radius, halfHeight, offset))
                    {
                        if (!ignored)
                        {
                            ignored = hit.node;
                            continue;
                        }
                        // A ray that starts inside it would find it again at once: on from
                        // under its lowest point.
                        const float bottom = hit.node->worldMatrix().m[13] + offset.y - halfHeight;
                        const float skip = std::max(0.05f, hit.point.y - bottom + 0.05f);
                        remaining -= hit.t + skip;
                        origin = hit.point + down * skip;
                        continue;
                    }
                    tallest = std::max(tallest, hit.point.y);
                    ++hits;
                    break;
                }
            }
            heights[static_cast<std::size_t>(z) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] =
                std::min(tallest, high.y);
        }
    }
    return hits;
}

} // namespace mh
