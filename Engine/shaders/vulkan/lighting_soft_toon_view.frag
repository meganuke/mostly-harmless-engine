#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "scene_light_frame.glsl"
#include "soft_toon.glsl"

// The Soft toon style for WebGPU: softToonLight and softToonRim are the ones
// lighting_soft_toon.frag uses (soft_toon.glsl). One pass sums the ambient draw and
// every light. The first directional reads the three cascades.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

void mhLightMain()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    vec4 albedoPacked = texture(uAlbedo, gUv);
    vec4 normalPacked = texture(uNormal, gUv);
    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    mhPrepareCascades(worldPos);
    if (isSkyDepth(depth))
    {
        fragColor = vec4(mhSkyBehind(gUv, uFrame.background.xyz), 1.0);
        return;
    }

    vec3 albedo = albedoPacked.rgb;
    float specular = clamp(albedoPacked.a, 0.0, 1.0);
    // The material's Cel: the value the Toon style reads as its rim.
    float cel = clamp(1.0 - unpackNormalExtra(normalPacked), 0.0, 1.0);
    vec3 N = unpackNormal(normalPacked);
    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);
    vec3 color = albedo * mhSkyAmbient(N, uFrame.ambient.rgb, mhSkyOccluderVisibility(worldPos, N)) * mhScreenMasks().r;
    // Only the lights of this pixel's cluster.
    mhClusterLookup(gUv, worldPos);
    int count = mhClusterLightCount();
    for (int slot = 0; slot < count; ++slot)
    {
        int i = mhClusterLight(slot);
        int type = int(uFrame.lightPosType[i].w);
        vec3 L;
        float atten;
        mhLightVector(
            type,
            uFrame.lightPosType[i].xyz,
            uFrame.lightDirRange[i].xyz,
            uFrame.lightDirRange[i].w,
            uFrame.lightSpot[i].xy,
            worldPos,
            L,
            atten);
        // Out of range or outside the cone: nothing to add, and no shadow lookup.
        if (atten <= 0.0)
        {
            continue;
        }
        vec3 light = uFrame.lightColorIntensity[i].rgb * uFrame.lightColorIntensity[i].a;
        float shadow = mhSceneShadow(i, N, L);
        color += softToonLight(albedo, specular, cel, N, V, L, shadow, type == 1) * light * atten;
    }
    color += albedo * softToonRim(N, V, cel);
    fragColor = vec4(color, 1.0);
}

// The scene's fog over what this pass wrote (scene_light_frame.glsl).
void main()
{
    mhLightMain();
    fragColor.rgb = mhSceneFog(vUv, fragColor.rgb);
}
