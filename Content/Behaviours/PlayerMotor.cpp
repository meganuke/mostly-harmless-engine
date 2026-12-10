#include "Behaviours/PlayerMotor.h"

#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/InputMap.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Vector3.h"

namespace
{

mh::CharacterController* characterOn(mh::Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (mh::CharacterController* character = object ? object->asCharacterController() : nullptr)
        {
            return character;
        }
    }
    return nullptr;
}

} // namespace

PlayerMotor::PlayerMotor(const mh::InputMap* actions, mh::Scene& scene)
    : m_actions(actions)
    , m_scene(scene)
{
}

void PlayerMotor::setWalkSpeed(float speed)
{
    if (speed < 0.1f)
    {
        speed = 0.1f;
    }
    if (speed > 50.f)
    {
        speed = 50.f;
    }
    m_walkSpeed = speed;
}

void PlayerMotor::onStart()
{
    m_controller = characterOn(m_node);
}

void PlayerMotor::onUpdate(float dt)
{
    (void)dt;
    if (!m_controller)
    {
        return;
    }

    mh::Camera* camera = m_scene.camera();
    if (!camera || !camera->node())
    {
        m_controller->setDesiredVelocity({});
        return;
    }

    const mh::Matrix4 world = camera->node()->worldMatrix();
    mh::vector3 forward{-world.m[8], -world.m[9], -world.m[10]};
    mh::vector3 right{world.m[0], world.m[1], world.m[2]};
    // Flatten to horizontal plane (camera pitch must not lift the capsule).
    forward.y = 0.f;
    right.y = 0.f;
    forward = forward.normalized();
    right = right.normalized();

    const float moveX = m_actions ? m_actions->axis("moveX") : 0.f;
    const float moveY = m_actions ? m_actions->axis("moveY") : 0.f;
    mh::vector3 move = right * moveX + forward * moveY;

    if (move.lengthSquared() > 0.f)
    {
        move = move.normalized() * m_walkSpeed;
    }
    // Engine applies gravity; Y intent stays zero.
    m_controller->setDesiredVelocity({move.x, 0.f, move.z});
}
