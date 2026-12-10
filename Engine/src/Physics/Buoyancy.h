#pragma once

#include "MostlyHarmless/Vector3.h"

#include <functional>

namespace mh
{

class Collider;
class PhysicsWorld;

// The liquid a body floats in, as LiquidVolume and LiquidSurface both give it.
struct BuoyancyLiquid
{
    // Kilograms a cubic metre, and how fast a body in it takes its velocity, per second.
    float density = 1000.f;
    float drag = 4.f;
    vector3 gravity{0.f, -9.81f, 0.f};
    // How far from the body's side the level is read: the liquid may be pushed out of
    // where the body is.
    float margin = 0.f;
    // The height of the surface over a point of the map. False where there is no liquid.
    std::function<bool(float x, float z, float& level)> level;
    // How the liquid moves at a point, metres a second. May be empty: it is still.
    std::function<vector3(const vector3& point)> stream;
};

// Archimedes on a dynamic body, as a change of its velocity: up by the weight of the
// liquid it displaces over its own mass, and toward the liquid's velocity. The body is its
// upright capsule (center, radius, halfHeight), and its density its mass override over its
// collider's volume, or water's with none. True when the liquid pushed it.
bool floatBody(
    PhysicsWorld& physics,
    Collider& collider,
    const vector3& center,
    float radius,
    float halfHeight,
    float dt,
    const BuoyancyLiquid& liquid);

} // namespace mh
