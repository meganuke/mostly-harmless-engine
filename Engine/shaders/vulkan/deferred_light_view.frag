#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "scene_light_frame.glsl"

// One pass sums ambient and every scene light. The Blinn term matches
// deferred_light.frag for a directional. The first directional reads the
// three cascades. Point and spot stay at 1.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

void mhLightMain()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    vec3 albedo = texture(uAlbedo, gUv).rgb;
    vec4 storedNormal = texture(uNormal, gUv);
    float depth = texture(uDepth, gUv).r;
    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    mhPrepareCascades(worldPos);
    vec3 N = unpackNormal(storedNormal);
    if (isSkyDepth(depth))
    {
        fragColor = vec4(mhSkyBehind(gUv, uFrame.background.rgb), 1.0);
        return;
    }

    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);
    vec3 color = albedo * mhSkyAmbient(N, uFrame.ambient.rgb);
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
        float nDotL = max(dot(N, L), 0.0);
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 32.0) * nDotL;
        color += (albedo * light * nDotL + spec * light * 0.35) * atten * shadow;
    }
    fragColor = vec4(color, 1.0);
}

// The scene's fog over what this pass wrote (scene_light_frame.glsl).
void main()
{
    mhLightMain();
    fragColor.rgb = mhSceneFog(vUv, fragColor.rgb);
}
