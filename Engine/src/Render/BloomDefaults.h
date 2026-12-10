#pragma once

namespace mh
{
namespace bloom
{

constexpr int kLevels = 5;

// Strength, threshold, knee and clamp are mh::BloomSettings: backends read the live values
// via RenderSystem::bloomSettings().

} // namespace bloom
} // namespace mh
