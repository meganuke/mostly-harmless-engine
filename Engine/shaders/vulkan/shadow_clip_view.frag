#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

// A clipped caster into its tile of the shadow atlas, as the desktop's shadow_cutout.frag: an
// alpha cutout drops what its albedo drops, and a masked face (FaceShade.h) is drawn twice,
// with its face shade the parts where the shade times the mask's red stays under 0.5, with
// minus it only the face, which shadowPass pushes back along the light. Depth only, so the
// raster's bias stays on. Both samples come first: WGSL wants them in uniform control flow.

layout(location = 0) in vec3 vObjectPos;
layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in vec2 vTexCoord;

#include "shadow_view_block.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
// White when the face has no mask.
layout(set = 1, binding = 1) uniform sampler2D uFaceMask;

void main()
{
    float alpha = texture(uAlbedo, vTexCoord).a;
    float mask = texture(uFaceMask, vTexCoord).r;
    lodDither(u.lod.x, u.lod.y);
    mhDissolveClip(vObjectPos, u.dissolve.x, u.dissolve.y, u.dissolve.z, u.dissolve.w);
    if (alpha < u.clip.x)
    {
        discard;
    }
    if (u.clip.y != 0.0)
    {
        bool face = mask * abs(u.clip.y) >= 0.5;
        if (face == (u.clip.y > 0.0))
        {
            discard;
        }
    }
}
