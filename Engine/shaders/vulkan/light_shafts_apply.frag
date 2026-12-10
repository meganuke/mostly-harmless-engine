#version 450
#extension GL_GOOGLE_include_directive : require

// The scene's light shafts onto the lit picture (LightShafts.h): the half-size march
// (light_shafts.frag) brought up to this pixel without crossing an edge. The pipeline adds
// it (ONE, ONE) and leaves the alpha.

#include "world_from_depth.glsl"
#include "fog_frame_vulkan.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 2, binding = 0) uniform sampler2D uShafts;

#define MH_SHAFTS_TEXTURE uShafts
#include "light_shafts_upsample.glsl"

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, uv, 0.0).r;
    float dist = kShaftOpenRay;
    if (depth > 0.0001)
    {
        dist = min(length(mhWorldFromDepthVk(uv, depth, uFrame.invViewProj) - uFrame.viewPos.xyz), kShaftOpenRay);
    }
    fragColor = vec4(mhShaftsUpsample(uv, dist), 0.0);
}
