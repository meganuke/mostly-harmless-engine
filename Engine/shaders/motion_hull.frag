#version 330 core
// The motion of the ink line (motion_hull.vert), written as motion.frag writes a mesh's.
#include "dissolve.glsl"

noperspective in vec3 vPrev;
in vec3 vObjectPos;

uniform float uDissolve;
uniform float uDissolveStyle;
uniform float uSweepMinY;
uniform float uSweepHeight;

#include "motion_uv.glsl"

out vec4 fragColor;

void main()
{
    // Where the dissolve took the line away, its pixel keeps what is behind it.
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    // RG and BA both store this previous uv; the caller masks BA unless the mesh's world
    // moved. w <= 0 leaves the written pair invalid.
    if (vPrev.z <= 0.0001)
    {
        fragColor = vec4(-1.0);
        return;
    }
    vec2 prevUv = motionPrevUv(vPrev, 0);
    fragColor = vec4(prevUv, prevUv);
}
