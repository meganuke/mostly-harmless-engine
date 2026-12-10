#version 330 core

noperspective in vec3 vPrev;

#include "motion_uv.glsl"

out vec4 fragColor;

void main()
{
    // RG and BA both store this previous uv. A clear texel is -1.
    // Vulkan masks one pair per pass. w <= 0 leaves the written pair invalid.
    if (vPrev.z <= 0.0001)
    {
        fragColor = vec4(-1.0);
        return;
    }
    vec2 prevUv = motionPrevUv(vPrev, 0);
    fragColor = vec4(prevUv, prevUv);
}
