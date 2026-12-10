#version 450
#extension GL_GOOGLE_include_directive : require
// The ink line's depth for WebGPU, whose passes read depth from the G-buffer's depth
// colour (gbuffer_cube.frag writes gl_FragCoord.z there): drawn after the transparent pass
// with the line's own vertex stage, so the depth of field finds the line at its mesh's
// distance and not at what is behind it.
#include "dissolve.glsl"
#include "transparent_block.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec3 vObjectPos;
layout(location = 2) in vec3 vTint;
layout(location = 3) in vec3 vFogPos;
// Red the depth; green the skin mark (gbuffer_cube.frag), which the line is not. The skin
// scatter read it before this pass.
layout(location = 0) out vec2 outDepth;

void main()
{
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    outDepth = vec2(gl_FragCoord.z, 0.0);
}
