#include <Jolt/Jolt.h>

#include "MostlyHarmless/CharacterController.h"

#include "MostlyHarmless/PhysicsWorld.h"

#include <algorithm>

namespace mh
{
namespace
{

float clampSize(float value)
{
    return std::clamp(value, 1e-4f, 1e4f);
}

} // namespace

CharacterController::CharacterController()
    : NodeObject(NodeObjectKind::CharacterController)
{
}

CharacterController::~CharacterController()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void CharacterController::setRadius(float radius)
{
    m_radius = clampSize(radius);
    rebuildBody();
}

void CharacterController::setHeight(float height)
{
    m_height = clampSize(height);
    rebuildBody();
}

void CharacterController::setMaxSlopeDegrees(float degrees)
{
    m_maxSlope = std::clamp(degrees, 0.f, 89.f);
    rebuildBody();
}

void CharacterController::setLayer(std::uint32_t layer)
{
    m_layer = layer == 0 ? kLayerCharacters : layer;
    rebuildBody();
}

void CharacterController::setDesiredVelocity(const vector3& velocityMetersPerSec)
{
    m_desiredVelocity = velocityMetersPerSec;
}

void CharacterController::bindWorld(PhysicsWorld* world)
{
    if (world)
    {
        world->bind(*this);
    }
}

void CharacterController::onDetached()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void CharacterController::rebuildBody()
{
    if (!m_world)
    {
        return;
    }
    PhysicsWorld* world = m_world;
    world->unbind(*this);
    world->bind(*this);
}

} // namespace mh
