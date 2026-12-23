#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's light shafts onto the lit picture (lightShaftsPass), as light_shafts_apply.frag:
// the half-size march brought up to this pixel without crossing an edge, added. The march
// and the G-buffer run their rows top first; the lit picture the other way, as the light pass
// writes it.
#include "world_from_depth.glsl"
#define MH_SCENE_FRAME_SEPARATE
#include "scene_light_frame.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// The march's picture, read texel by texel.
layout(set = 0, binding = 5) uniform texture2D uShaftsTexture;
#define MH_SHAFTS_TEXTURE uShaftsTexture
#include "light_shafts_upsample.glsl"

void main()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(MH_SCENE_DEPTH, gUv, 0.0).r;
    float dist = kShaftOpenRay;
    bool background = depth <= 0.0001;
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthVk(gUv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(gUv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        worldPos = uFrame.viewPos.xyz + (len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0));
    }
    else
    {
        worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
        dist = min(length(worldPos - uFrame.viewPos.xyz), kShaftOpenRay);
    }
    fragColor = vec4(mhShaftsOverFog(mhShaftsUpsample(gUv, dist), worldPos, background), 0.0);
}
