#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

layout(location = 1) in float vAlphaCutoff;
layout(location = 2) in vec3 vObjectPos;
layout(location = 3) in vec2 vTexCoord;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
// A masked face (FaceShade.h): binding 4 of the material set, white when there is none.
layout(set = 1, binding = 4) uniform sampler2D uFaceMask;

layout(push_constant) uniform LodPush
{
    layout(offset = 128) float lodFade;
    layout(offset = 132) float lodInvert;
    layout(offset = 136) float dissolve;
    layout(offset = 140) float dissolveStyle;
    layout(offset = 144) float sweepMinY;
    layout(offset = 148) float sweepHeight;
    // A masked face, drawn twice (shadow_cutout.frag for OpenGL): with its faceShade, the
    // parts where faceShade times the mask's red stays under 0.5; with minus it, only the
    // face, which the caller draws pushed back along the light. 0 for any other caster.
    layout(offset = 152) float faceShade;
} uLod;

void main()
{
    lodDither(uLod.lodFade, uLod.lodInvert);
    mhDissolveClip(vObjectPos, uLod.dissolve, uLod.dissolveStyle, uLod.sweepMinY, uLod.sweepHeight);
    if (texture(uAlbedo, vTexCoord).a < vAlphaCutoff)
    {
        discard;
    }
    if (uLod.faceShade != 0.0)
    {
        bool face = texture(uFaceMask, vTexCoord).r * abs(uLod.faceShade) >= 0.5;
        if (face == (uLod.faceShade > 0.0))
        {
            discard;
        }
    }
}
