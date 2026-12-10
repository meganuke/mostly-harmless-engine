#version 400 core

// The scene's fog over the lit picture (Fog.h, fog.glsl): after the light and its
// reflections, before the transparent draws. It blends its colour in by how much of each
// pixel it covers (SRC_ALPHA, ONE_MINUS_SRC_ALPHA), the alpha channel left as it is.

in vec2 vUv;

uniform sampler2D uDepth;
uniform mat4 uInvViewProj;
uniform vec4 uFog[19];
#define MH_FOG(i) uFog[i]

out vec4 fragColor;

#include "world_from_depth.glsl"
#include "fog.glsl"

void main()
{
    float depth = texture(uDepth, vUv).r;
    // Cleared reverse-Z depth: nothing was drawn here, the ray leaves the scene.
    bool background = depth <= 0.0001;
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthGl(vUv, 0.25, uInvViewProj) - mhWorldFromDepthGl(vUv, 0.75, uInvViewProj);
        float len = length(ray);
        worldPos = MH_FOG(3).xyz + (len > 0.000001 ? ray / len : MH_FOG(4).xyz);
    }
    else
    {
        worldPos = mhWorldFromDepthGl(vUv, depth, uInvViewProj);
    }
    fragColor = mhFog(worldPos, background);
}
