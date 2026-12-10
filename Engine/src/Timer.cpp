#include "MostlyHarmless/Timer.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#else
#include <SDL.h>
#endif

namespace mh
{

void Timer::start()
{
#if defined(__EMSCRIPTEN__)
    m_lastTick = static_cast<std::uint64_t>(emscripten_get_now());
#else
    m_lastTick = SDL_GetTicks64();
#endif
    m_deltaTime = 0.f;
}

void Timer::update()
{
#if defined(__EMSCRIPTEN__)
    const std::uint64_t now = static_cast<std::uint64_t>(emscripten_get_now());
#else
    const std::uint64_t now = SDL_GetTicks64();
#endif
    m_deltaTime = static_cast<float>(now - m_lastTick) / 1000.f;
    m_lastTick = now;
}

} // namespace mh
