#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "scene_light_frame.glsl"
#include "reflection_fallback.glsl"

// disneyBrdf matches lighting_disney.frag. One pass sums the ambient draw and
// every light. The first directional reads the three cascades. The alpha is the luminance of
// the diffuse part, as on the desktop: the skin scatter spreads that share (skin_scatter.glsl).
// The fog is a pass of its own after the skin scatter, the indirect light and the screen
// reflection (distance_fog_view.frag), which read this picture unfogged as on the desktop.

const float kPi = 3.14159265;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

vec3 disneyBrdf(vec3 baseColor, float metallic, float roughness, vec3 N, vec3 V, vec3 L, out vec3 diffuseOut)
{
    diffuseOut = vec3(0.0);
    // Clamped at both ends. Two unit vectors that line up can give a dot product a hair
    // over 1, and pow of the negative base further down is NaN.
    float nDotL = clamp(dot(N, L), 0.0, 1.0);
    float nDotV = clamp(dot(N, V), 0.0, 1.0);
    if (nDotL <= 0.0)
    {
        return vec3(0.0);
    }
    vec3 H = normalize(L + V);
    float nDotH = clamp(dot(N, H), 0.0, 1.0);
    float lDotH = clamp(dot(L, H), 0.0, 1.0);

    float a = max(roughness * roughness, 0.001);
    float a2 = a * a;
    float d = nDotH * nDotH * (a2 - 1.0) + 1.0;
    float D = a2 / (kPi * d * d);

    float k = (roughness + 1.0) * (roughness + 1.0) / 8.0;
    float gV = nDotV / (nDotV * (1.0 - k) + k);
    float gL = nDotL / (nDotL * (1.0 - k) + k);
    float G = gV * gL;

    vec3 f0 = mix(vec3(0.04), baseColor, metallic);
    vec3 F = f0 + (vec3(1.0) - f0) * pow(1.0 - lDotH, 5.0);

    vec3 spec = (D * G * F) / max(4.0 * nDotL * nDotV, 0.0001);

    float fd90 = 0.5 + 2.0 * lDotH * lDotH * roughness;
    float fl = pow(1.0 - nDotL, 5.0);
    float fv = pow(1.0 - nDotV, 5.0);
    float disneyDiffuse = (1.0 + (fd90 - 1.0) * fl) * (1.0 + (fd90 - 1.0) * fv) / kPi;
    vec3 diffuse = (1.0 - metallic) * baseColor * disneyDiffuse;
    diffuseOut = diffuse * nDotL;
    return (diffuse + spec) * nDotL;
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

    vec3 baseColor = albedoPacked.rgb;
    float metallic = clamp(albedoPacked.a, 0.0, 1.0);
    float roughness = clamp(unpackNormalExtra(normalPacked), 0.04, 1.0);
    vec3 N = unpackNormal(normalPacked);
    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);

    // Under cover the sky's light and its reflection go, as on the desktop.
    float skyVisibility = mhSkyOccluderVisibility(worldPos, N);
    vec3 diffuseLit = baseColor * mhSkyAmbient(N, uFrame.ambient.rgb, skyVisibility) * (1.0 - metallic) * mhScreenMasks().r;
    vec3 color = diffuseLit + reflectionFallback(N, V, baseColor, metallic, roughness, skyVisibility);
    float diffuseLum = dot(diffuseLit, vec3(0.2126, 0.7152, 0.0722));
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
        vec3 diffuseTerm = vec3(0.0);
        vec3 brdf = disneyBrdf(baseColor, metallic, roughness, N, V, L, diffuseTerm);
        color += brdf * light * atten * shadow;
        diffuseLum += dot(diffuseTerm * light * atten * shadow, vec3(0.2126, 0.7152, 0.0722));
    }
    fragColor = vec4(color, diffuseLum);
}

void main()
{
    mhLightMain();
}
