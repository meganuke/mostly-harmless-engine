#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

layout(location = 0) in vec3 vViewPos;
layout(location = 1) in float vFar;
layout(location = 2) in vec3 vObjectPos;

layout(push_constant) uniform LodPush
{
    layout(offset = 128) float lodFade;
    layout(offset = 132) float lodInvert;
    layout(offset = 136) float dissolve;
    layout(offset = 140) float dissolveStyle;
    layout(offset = 144) float sweepMinY;
    layout(offset = 148) float sweepHeight;
} uLod;

void main()
{
    lodDither(uLod.lodFade, uLod.lodInvert);
    mhDissolveClip(vObjectPos, uLod.dissolve, uLod.dissolveStyle, uLod.sweepMinY, uLod.sweepHeight);
    float dist = length(vViewPos);
    gl_FragDepth = dist / max(vFar, 0.001);
}
