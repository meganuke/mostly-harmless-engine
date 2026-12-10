#pragma once

#include "MostlyHarmless/RenderSystem.h"

#include <cstring>

namespace mh
{

// How a transparent draw blends into what is behind it, as the scene's fog takes it
// (fog.glsl, mhFogForward): 0 premultiplied alpha or opaque, 1 added, 2 multiplied, 3 left
// alone. A distortion shows the picture behind it, which the fog already covers, so it
// is left alone. The same code on every backend.
inline int fogBlendCode(bool opaque, TransparentBlend blend, const char* shader)
{
    if (shader && std::strncmp(shader, "particle_distortion", 19) == 0)
    {
        return 3;
    }
    if (opaque)
    {
        return 0;
    }
    if (blend == TransparentBlend::Additive || blend == TransparentBlend::Emissive || blend == TransparentBlend::Subtract)
    {
        return 1;
    }
    if (blend == TransparentBlend::Multiply)
    {
        return 2;
    }
    return 0;
}

} // namespace mh
