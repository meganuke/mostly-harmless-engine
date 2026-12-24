#version 450
#extension GL_GOOGLE_include_directive : require

// The scene's fog over the lit picture (Fog.h, fog.glsl): after the light and its
// reflections, before the transparent draws. The pipeline blends its colour in by how much
// of each pixel it covers (SRC_ALPHA, ONE_MINUS_SRC_ALPHA) and leaves the alpha channel.

#include "world_from_depth.glsl"
#define MH_FOG_NO_PICTURE
#include "fog_frame_vulkan.glsl"
#include "fog.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 1, binding = 2) uniform sampler2D uDepth;

void main()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    // Cleared reverse-Z depth: nothing was drawn here, the ray leaves the scene.
    bool background = depth <= 0.0001;
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthVk(gUv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(gUv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        worldPos = MH_FOG(3).xyz + (len > 0.000001 ? ray / len : MH_FOG(4).xyz);
    }
    else
    {
        worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    }
    fragColor = mhFog(worldPos, background);
}
