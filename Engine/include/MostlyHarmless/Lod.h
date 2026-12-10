#pragma once

#include "MostlyHarmless/Api.h"

namespace mh
{

// The project's level-of-detail settings (project.json "graphics" > "lod"). One for the
// whole program: the game sets it at start from the project, and a behaviour (an options
// menu) may set it again at any time; the next frame draws with it.
struct LodSettings
{
    // 0.25 to 4. Every distance of detail in the engine is multiplied by it: above 1 the
    // detail lasts farther (a mesh keeps its authored triangles while smaller on screen, a
    // swarm's distances grow), below 1 it is dropped sooner. 1 changes nothing.
    float bias = 1.f;
    // Characters with an Animator far from the camera are posed less often, and not at
    // all when farther still or out of every view (Scene::updateAnimation). Off: every
    // one is posed every frame. A clip's time and its events go on either way.
    bool animation = false;
    // Up to here, in metres from the camera, a character is posed every frame.
    float animationDistance = 60.f;
    // From here on it is not posed. Between the two, one frame in kAnimationLodStride.
    float animationStopDistance = 150.f;
};

inline constexpr float kLodBiasMin = 0.25f;
inline constexpr float kLodBiasMax = 4.f;
inline constexpr int kAnimationLodStride = 3;

// The settings with every number inside its range (a NaN becomes the default).
MH_API LodSettings sanitizeLod(const LodSettings& settings);

MH_API void setLodSettings(const LodSettings& settings);
MH_API const LodSettings& lodSettings();

// The screen size a mesh's level of detail is chosen with (lodScreenExtent, DepthPrepass.h)
// under a bias. At 1 it is the size given. Above 1 both thresholds are met by smaller
// sizes. Below 1 only the coarse one moves: a mesh as large as the depth pre-pass takes
// (kMeshLodFullExtent) keeps its authored triangles whatever the bias, as that pass needs.
MH_API float lodBiasedExtent(float ndcExtent, float bias);

} // namespace mh
