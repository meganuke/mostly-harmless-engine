#pragma once

#include "MostlyHarmless/ColorGrade.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"

namespace mh
{

// What a tonemap binds for the scene's colour grade (ColorGrade.h), the same on every
// backend. grade_lut.glsl, applySceneGradeBlend, takes it as it is.
struct SceneGradeBind
{
    // The first table, or null for the neutral strip in its place: a scene with only a
    // second table crosses to it from the picture itself.
    Texture* lut = nullptr;
    // The second table, or null when there is nothing to cross to.
    Texture* blendLut = nullptr;
    // How much of the graded colour replaces the picture's, 0 (no grade) to 1.
    float strength = 0.f;
    // How far the first table's colour goes toward the second's, 0 to 1.
    float blend = 0.f;
};

// A table counts only once the renderer has made its image.
inline SceneGradeBind sceneGradeBind(const RenderSystem& renderSystem)
{
    SceneGradeBind bind;
    Texture* first = renderSystem.colorGradeLut();
    Texture* second = renderSystem.colorGradeBlendLut();
    const bool hasFirst = first && first->gpu() && renderSystem.colorGradeStrength() > 0.f;
    const bool hasSecond = second && second->gpu() && renderSystem.colorGradeBlend() > 0.f;
    if (hasFirst)
    {
        bind.lut = first;
        bind.strength = renderSystem.colorGradeStrength();
    }
    if (hasSecond)
    {
        bind.blendLut = second;
        bind.blend = renderSystem.colorGradeBlend();
        if (!hasFirst)
        {
            bind.strength = renderSystem.colorGradeBlendStrength();
        }
    }
    if (!(bind.strength > 0.f))
    {
        return SceneGradeBind{};
    }
    return bind;
}

} // namespace mh
