#version 450
#extension GL_GOOGLE_include_directive : require

// The scene's light shafts onto the lit picture (LightShafts.h): the half-size march
// (light_shafts.frag) brought up to this pixel without crossing an edge. The pipeline adds
// it (ONE, ONE) and leaves the alpha.

#include "world_from_depth.glsl"
#define MH_FOG_NO_PICTURE
#include "fog_frame_vulkan.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 2, binding = 0) uniform sampler2D uShafts;

#include "fog.glsl"
#define MH_SHAFTS_TEXTURE uShafts
#include "light_shafts_upsample.glsl"

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, uv, 0.0).r;
    float dist = kShaftOpenRay;
    bool background = depth <= 0.0001;
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthVk(uv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(uv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        worldPos = uFrame.viewPos.xyz + (len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0));
    }
    else
    {
        worldPos = mhWorldFromDepthVk(uv, depth, uFrame.invViewProj);
        dist = min(length(worldPos - uFrame.viewPos.xyz), kShaftOpenRay);
    }
    fragColor = vec4(mhShaftsOverFog(mhShaftsUpsample(uv, dist), worldPos, background), 0.0);
}
