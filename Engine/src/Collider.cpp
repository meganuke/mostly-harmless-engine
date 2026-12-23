#include "MostlyHarmless/Collider.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"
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

const char* colliderLabel(const Collider& collider)
{
    if (const Node* node = collider.node())
    {
        if (!node->name().empty())
        {
            return node->name().c_str();
        }
    }
    return "collider";
}

void keepMeshStatic(Collider& collider, MotionType requested)
{
    if (collider.shape() != ColliderShape::Mesh || requested == MotionType::Static)
    {
        return;
    }
    logError("Collider '%s': triangle meshes stay static", colliderLabel(collider));
}

} // namespace

Collider::Collider()
    : NodeObject(NodeObjectKind::Collider)
{
}

Collider::~Collider()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void Collider::setShape(ColliderShape shape)
{
    m_shape = shape;
    if (m_shape == ColliderShape::Capsule)
    {
        const float minHeight = capsuleMinTotalHeight(m_radius);
        if (m_height < minHeight)
        {
            m_height = minHeight;
        }
    }
    if (m_shape == ColliderShape::HeightField || m_shape == ColliderShape::Mesh)
    {
        keepMeshStatic(*this, m_motion);
        m_motion = MotionType::Static;
    }
    if (m_shape != ColliderShape::HeightField)
    {
        m_hfSamples.clear();
        m_hfSampleCount = 0;
        ++m_hfVersion;
    }
    rebuildBody();
}

void Collider::setHalfExtents(const vector3& halfExtents)
{
    m_halfExtents = {clampSize(halfExtents.x), clampSize(halfExtents.y), clampSize(halfExtents.z)};
    rebuildBody();
}

void Collider::setRadius(float radius)
{
    m_radius = clampSize(radius);
    if (m_shape == ColliderShape::Capsule)
    {
        const float minHeight = capsuleMinTotalHeight(m_radius);
        if (m_height < minHeight)
        {
            m_height = minHeight;
        }
    }
    rebuildBody();
}

void Collider::setHeight(float height)
{
    m_height = clampSize(height);
    if (m_shape == ColliderShape::Capsule)
    {
        const float minHeight = capsuleMinTotalHeight(m_radius);
        if (m_height < minHeight)
        {
            m_height = minHeight;
        }
    }
    rebuildBody();
}

void Collider::setHeightField(std::vector<float> samples, int sampleCount, float sampleSpacing)
{
    m_shape = ColliderShape::HeightField;
    m_motion = MotionType::Static;
    m_hfSampleCount = std::max(sampleCount, 0);
    m_hfSampleSpacing = clampSize(sampleSpacing);
    m_hfSamples = std::move(samples);
    const std::size_t need = static_cast<std::size_t>(m_hfSampleCount) * static_cast<std::size_t>(m_hfSampleCount);
    if (m_hfSamples.size() < need)
    {
        m_hfSamples.resize(need, 0.f);
    }
    else if (m_hfSamples.size() > need)
    {
        m_hfSamples.resize(need);
    }
    ++m_hfVersion;
    rebuildBody();
}

void Collider::setCollisionMesh(const std::string& id, Mesh* mesh)
{
    m_meshId = id;
    m_mesh = mesh;
    m_meshParts.clear();
    m_shape = ColliderShape::Mesh;
    keepMeshStatic(*this, m_motion);
    m_motion = MotionType::Static;
    if (!m_hfSamples.empty() || m_hfSampleCount != 0)
    {
        m_hfSamples.clear();
        m_hfSampleCount = 0;
        ++m_hfVersion;
    }
    rebuildBody();
}

void Collider::setCollisionMeshParts(std::vector<const Mesh*> parts)
{
    m_meshId.clear();
    m_mesh = nullptr;
    m_meshParts = std::move(parts);
    m_shape = ColliderShape::Mesh;
    keepMeshStatic(*this, m_motion);
    m_motion = MotionType::Static;
    if (!m_hfSamples.empty() || m_hfSampleCount != 0)
    {
        m_hfSamples.clear();
        m_hfSampleCount = 0;
        ++m_hfVersion;
    }
    rebuildBody();
}

void Collider::setMassOverride(float mass)
{
    if (!(mass > 0.f))
    {
        clearMassOverride();
        return;
    }
    m_massOverride = true;
    m_mass = std::clamp(mass, 1.0e-3f, 1.0e6f);
    rebuildBody();
}

void Collider::clearMassOverride()
{
    if (!m_massOverride)
    {
        return;
    }
    m_massOverride = false;
    rebuildBody();
}

void Collider::setCcd(bool ccd)
{
    m_ccd = ccd;
    rebuildBody();
}

void Collider::setMotionType(MotionType type)
{
    if (m_shape == ColliderShape::HeightField || m_shape == ColliderShape::Mesh)
    {
        keepMeshStatic(*this, type);
        m_motion = MotionType::Static;
    }
    else
    {
        m_motion = type;
    }
    rebuildBody();
}

void Collider::setTrigger(bool trigger)
{
    m_trigger = trigger;
    rebuildBody();
}

void Collider::setLayer(std::uint32_t layer)
{
    m_layer = layer == 0 ? kLayerDefault : layer;
    rebuildBody();
}

void Collider::setFriction(float friction)
{
    m_friction = friction;
    rebuildBody();
}

void Collider::setRestitution(float restitution)
{
    m_restitution = restitution;
    rebuildBody();
}

void Collider::setLinearDamping(float linearDamping)
{
    m_linearDamping = std::max(0.f, linearDamping);
    if (m_world)
    {
        m_world->setBodyDamping(*this, m_linearDamping, m_angularDamping);
    }
}

void Collider::setAngularDamping(float angularDamping)
{
    m_angularDamping = std::max(0.f, angularDamping);
    if (m_world)
    {
        m_world->setBodyDamping(*this, m_linearDamping, m_angularDamping);
    }
}

void Collider::setPlanar(bool planar)
{
    if (m_planar == planar)
    {
        return;
    }
    m_planar = planar;
    rebuildBody();
}

void Collider::setOneWay(bool oneWay)
{
    m_oneWay = oneWay;
}

void Collider::setLockRotation(int axis, bool locked)
{
    if (axis < 0 || axis > 2 || m_lockRotation[axis] == locked)
    {
        return;
    }
    m_lockRotation[axis] = locked;
    rebuildBody();
}

bool Collider::lockRotation(int axis) const
{
    if (axis < 0 || axis > 2)
    {
        return false;
    }
    return m_lockRotation[axis];
}

void Collider::setCenter(const vector3& center)
{
    m_center = center;
    rebuildBody();
}

void Collider::setEulerDegrees(const vector3& eulerDegrees)
{
    m_euler = eulerDegrees;
    rebuildBody();
}

void Collider::bindWorld(PhysicsWorld* world)
{
    if (world)
    {
        world->bind(*this);
    }
}

void Collider::onDetached()
{
    if (m_world)
    {
        m_world->unbind(*this);
    }
}

void Collider::rebuildBody()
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
