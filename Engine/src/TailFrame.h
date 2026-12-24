#pragma once

#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/Vector3.h"

namespace mh
{

class PhysicsWorld;
class Scene;

// What the TailAnimators of a scene are given for one update, worked out once for all of them.
struct TailFrame
{
    Scene* scene = nullptr;
    // Null while the scene has no physics.
    PhysicsWorld* physics = nullptr;
    // The scene's camera, when it has one.
    bool hasCamera = false;
    vector3 eye{};
    Frustum view{};
};

} // namespace mh
