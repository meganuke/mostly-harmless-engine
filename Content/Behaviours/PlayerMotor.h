#pragma once

#include "MostlyHarmless/Behaviour.h"

namespace mh
{
class CharacterController;
class InputMap;
class Scene;
}

// Game-only: moveX/moveY actions → camera-relative CharacterController::setDesiredVelocity.
// Engine keeps gravity / CharacterVirtual; this only sets horizontal intent.
class PlayerMotor : public mh::Behaviour
{
public:
    PlayerMotor(const mh::InputMap* actions, mh::Scene& scene);

    void onStart() override;
    void onUpdate(float dt) override;

    bool active() const { return m_controller != nullptr && alive(); }

    float walkSpeed() const { return m_walkSpeed; }
    void setWalkSpeed(float speed);

private:
    const mh::InputMap* m_actions = nullptr;
    mh::Scene& m_scene;
    mh::CharacterController* m_controller = nullptr;
    float m_walkSpeed = 4.f;
};
