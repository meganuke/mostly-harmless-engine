#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

// A point light's face in the shadow atlas, as shadow_point.frag: the depth is the distance to
// the light over its far plane, the same in every face, which cube_shadow.glsl compares.

layout(location = 0) in vec3 vObjectPos;
layout(location = 1) in vec3 vWorldPos;

#include "shadow_view_block.glsl"

void main()
{
    lodDither(u.lod.x, u.lod.y);
    mhDissolveClip(vObjectPos, u.dissolve.x, u.dissolve.y, u.dissolve.z, u.dissolve.w);
    gl_FragDepth = length(vWorldPos - u.light.xyz) / max(u.light.w, 0.001);
}
