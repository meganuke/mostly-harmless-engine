#include "Behaviours/CameraFollow.h"

#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Scene.h"

#include <cmath>

namespace
{

mh::vector3 worldPos(const mh::Node& node)
{
    const mh::Matrix4 world = node.worldMatrix();
    return {world.m[12], world.m[13], world.m[14]};
}

mh::Camera* cameraOn(mh::Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (mh::Camera* camera = object ? object->asCamera() : nullptr)
        {
            return camera;
        }
    }
    return nullptr;
}

void lookAtNode(mh::Node& node, const mh::vector3& target)
{
    if (mh::Camera* camera = cameraOn(&node))
    {
        camera->lookAt(target);
        return;
    }

    const mh::vector3 eye = worldPos(node);
    mh::vector3 to = target - eye;
    if (to.lengthSquared() < 1.0e-12f)
    {
        return;
    }
    const mh::Matrix4 view = mh::Matrix4::lookAt(eye, target, {0.f, 1.f, 0.f});
    mh::Matrix4 world = view.inverse();
    if (node.parent())
    {
        world = node.parent()->worldMatrix().inverse() * world;
    }

    mh::Matrix4 rotation = mh::Matrix4::identity();
    rotation.m[0] = world.m[0];
    rotation.m[1] = world.m[1];
    rotation.m[2] = world.m[2];
    rotation.m[4] = world.m[4];
    rotation.m[5] = world.m[5];
    rotation.m[6] = world.m[6];
    rotation.m[8] = world.m[8];
    rotation.m[9] = world.m[9];
    rotation.m[10] = world.m[10];
    node.setRotation(mh::quaternion::fromMatrix(rotation));
}

void setWorldPosition(mh::Node& node, const mh::vector3& worldDesired)
{
    if (mh::Node* parent = node.parent())
    {
        const mh::Matrix4 invParent = parent->worldMatrix().inverse();
        const float x = worldDesired.x;
        const float y = worldDesired.y;
        const float z = worldDesired.z;
        node.setPosition({
            invParent.m[0] * x + invParent.m[4] * y + invParent.m[8] * z + invParent.m[12],
            invParent.m[1] * x + invParent.m[5] * y + invParent.m[9] * z + invParent.m[13],
            invParent.m[2] * x + invParent.m[6] * y + invParent.m[10] * z + invParent.m[14],
        });
        return;
    }
    node.setPosition(worldDesired);
}

} // namespace

CameraFollow::CameraFollow(mh::Scene& scene)
    : m_scene(scene)
{
}

void CameraFollow::setTargetName(std::string name)
{
    m_targetName = std::move(name);
}

void CameraFollow::setOffset(const mh::vector3& offset)
{
    m_offset = offset;
}

void CameraFollow::setSmooth(float smooth)
{
    if (smooth < 0.f)
    {
        smooth = 0.f;
    }
    m_smooth = smooth;
}

void CameraFollow::onUpdate(float /*dt*/)
{
    // Intentional no-op: follow pose is applied in onLateUpdate after physics.
}

void CameraFollow::onLateUpdate(float dt)
{
    if (!alive() || !m_node)
    {
        return;
    }
    if (m_targetName.empty())
    {
        return;
    }

    mh::Node* target = m_scene.root().find(m_targetName);
    if (!target)
    {
        return;
    }

    const mh::vector3 targetWorld = worldPos(*target);
    const mh::vector3 desiredWorld = targetWorld + m_offset;
    mh::vector3 nextWorld = desiredWorld;
    if (m_smooth > 0.f)
    {
        const mh::vector3 current = worldPos(*m_node);
        // Exponential approach; smooth is approximate time constant in seconds.
        const float t = 1.f - std::exp(-dt / m_smooth);
        nextWorld = current + (desiredWorld - current) * t;
    }

    setWorldPosition(*m_node, nextWorld);
    lookAtNode(*m_node, targetWorld);
}
