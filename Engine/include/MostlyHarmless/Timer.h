#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>

namespace mh
{

class MH_API Timer
{
public:
    void start();
    void update();
    float deltaTime() const { return m_deltaTime; }
    // Replaces this frame's step. The next update() still measures the wall clock.
    void setDeltaTime(float seconds) { m_deltaTime = seconds; }

private:
    std::uint64_t m_lastTick = 0;
    float m_deltaTime = 0.f;
};

} // namespace mh
