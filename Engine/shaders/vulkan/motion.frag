#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) noperspective in vec3 vPrev;
layout(location = 0) out vec4 fragColor;

#include "motion_uv.glsl"

void main()
{
    // RG and BA both store this previous uv. A clear texel is -1.
    // The temporal pass masks RG. The shutter pass masks BA. w <= 0 leaves that pair invalid.
    if (vPrev.z <= 0.0001)
    {
        fragColor = vec4(-1.0);
        return;
    }
    vec2 prevUv = motionPrevUv(vPrev, 1);
    fragColor = vec4(prevUv, prevUv);
}
