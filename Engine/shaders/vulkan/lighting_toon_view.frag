#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "scene_light_frame.glsl"

// toonShade and toonLight match lighting_toon.frag. One pass sums the ambient
// draw and every light. The first directional reads the three cascades.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// The scene's Toon settings (Toon.h): the two thresholds split the light into the full
// band, the middle one and the shade, which keeps the shade colour of each light.
vec3 toonShade(float nDotL, float shadow)
{
    float lit = max(nDotL, 0.0) * mix(0.55, 1.0, shadow);
    float band = lit > MH_STYLE(0).w ? 1.0 : (lit > MH_STYLE(1).x ? MH_STYLE(1).y : 0.0);
    return vec3(band * lit * MH_STYLE(1).z) + MH_STYLE(0).rgb * (lit > MH_STYLE(1).x ? 0.0 : 1.0);
}

vec3 toonLight(vec3 albedo, float specular, vec3 N, vec3 V, vec3 L, float shadow)
{
    float nDotL = dot(N, L);
    vec3 shade = toonShade(nDotL, shadow);
    vec3 H = normalize(L + V);
    float specMask = step(0.0, nDotL) * shadow;
    float spec = step(0.5, pow(max(dot(N, H), 0.0), max(MH_STYLE(2).y, 1.0))) * specular * specMask * MH_STYLE(1).w;
    return albedo * shade + vec3(spec);
}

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
    float rimStrength = clamp(1.0 - unpackNormalExtra(normalPacked), 0.0, 1.0);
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
        color += toonLight(albedo, specular, N, V, L, shadow) * light * atten;
    }
    float rim = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), max(MH_STYLE(2).z, 0.05)) * rimStrength * MH_STYLE(2).x;
    color += albedo * rim;
    fragColor = vec4(color, 1.0);
}

// The scene's fog over what this pass wrote (scene_light_frame.glsl).
void main()
{
    mhLightMain();
    fragColor.rgb = mhSceneFog(vUv, fragColor.rgb);
}
