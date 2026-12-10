#version 450
#extension GL_GOOGLE_include_directive : require
#include "lod_dither.glsl"
#include "dissolve.glsl"

// A caster's depth into its tile of the shadow atlas, depth only: it writes no colour and no
// gl_FragDepth, so the raster's depth bias stays on it, as on the desktop (shadow.frag). A
// dissolving mesh, or one span of a LOD cross-fade, drops the same pixels from its shadow.

layout(location = 0) in vec3 vObjectPos;
layout(location = 1) in vec3 vWorldPos;

#include "shadow_view_block.glsl"

void main()
{
    lodDither(u.lod.x, u.lod.y);
    mhDissolveClip(vObjectPos, u.dissolve.x, u.dissolve.y, u.dissolve.z, u.dissolve.w);
}
