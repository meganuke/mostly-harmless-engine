#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

layout(location = 0) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

layout(push_constant) uniform OutlinePush
{
    layout(offset = 128) vec4 color;
    layout(offset = 144) float lodFade;
    layout(offset = 148) float lodInvert;
    layout(offset = 152) float dissolve;
    layout(offset = 156) float dissolveStyle;
    layout(offset = 160) float sweepMinY;
    layout(offset = 164) float sweepHeight;
} u;

void main()
{
    lodDither(u.lodFade, u.lodInvert);
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    fragColor = vec4(u.color.rgb, 1.0);
}
