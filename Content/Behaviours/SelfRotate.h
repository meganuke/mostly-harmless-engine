#pragma once

#include "MostlyHarmless/Behaviour.h"

// Game-only: spins the attached node about local Y (replaces Game.cpp empty-node rotateY).
class SelfRotate : public mh::Behaviour
{
public:
    void onUpdate(float dt) override;

    float degreesPerSecond() const { return m_degreesPerSecond; }
    void setDegreesPerSecond(float degrees);

private:
    float m_degreesPerSecond = 40.f;
};
