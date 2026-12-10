#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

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
    // Directional and spot. This shader must not write gl_FragDepth. The point
    // light does, in shadow_point.frag. One shader that writes it on any path
    // leaves the other path's depth undefined, and the sun's map turns to noise.
}
