#version 450
#extension GL_GOOGLE_include_directive : require

#include "lod_dither.glsl"
#include "dissolve.glsl"

layout(location = 0) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

layout(push_constant) uniform PushConstants
{
    layout(offset = 0) mat4 mvp;
    layout(offset = 64) mat4 model;
    layout(offset = 128) vec4 color;
    layout(offset = 184) float lodFade;
    layout(offset = 188) float lodInvert;
    layout(offset = 192) float dissolve;
    layout(offset = 196) float dissolveStyle;
    layout(offset = 200) float sweepMinY;
    layout(offset = 204) float sweepHeight;
} u;

void main()
{
    lodDither(u.lodFade, u.lodInvert);
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    fragColor = vec4(1.0, 0.0, 0.0, 1.0);
}
