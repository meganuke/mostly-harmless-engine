#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's motion of the ink line (motion_hull.frag on the desktop), written as motion.frag
// writes a mesh's. The dissolve reads the line's own block.
#include "dissolve.glsl"

layout(location = 0) noperspective in vec3 vPrev;
layout(location = 1) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

#include "transparent_block.glsl"
#include "motion_uv.glsl"

void main()
{
    // Where the dissolve took the line away, its pixel keeps what is behind it.
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    // RG and BA both store this previous uv; the pipeline's mask picks the pair. w <= 0
    // leaves it invalid.
    if (vPrev.z <= 0.0001)
    {
        fragColor = vec4(-1.0);
        return;
    }
    vec2 prevUv = motionPrevUv(vPrev, 1);
    fragColor = vec4(prevUv, prevUv);
}
