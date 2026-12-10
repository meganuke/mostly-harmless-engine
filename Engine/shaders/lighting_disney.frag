#version 400 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"

#include "light_block.glsl"
// The clustered light grid (LightClusters.h), as a buffer texture.
uniform usamplerBuffer uLightClusters;
#define MH_CLUSTER_WORD(index) texelFetch(uLightClusters, index).r
#include "light_clusters.glsl"
#define MAX_SHADOW_LIGHTS 16

in vec2 vUv;
uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform sampler2D uDepth;
uniform mat4 uInvViewProj;
uniform vec3 uViewPos;
uniform int uLightCount;
uniform int uLightIndex;
uniform vec3 uAmbient;
uniform vec3 uBackground;
uniform vec4 uSky[20];
#define MH_SKY(i) uSky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube
#define MH_SKY_WORLD(uv, depth) mhWorldFromDepthGl(uv, depth, uInvViewProj)
#include "sky.glsl"
#include "reflection_fallback.glsl"
uniform sampler2D uShadowMask;
uniform sampler2D uOcclusion;
uniform int uShadowMaskIndex;

out vec4 fragColor;

const float kPi = 3.14159265;

#include "shadow_atlas_gl.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"

#include "light_shadow.glsl"
#define MH_SKY_VULKAN_DEPTH false
#include "sky_visibility.glsl"



vec3 disneyBrdf(vec3 baseColor, float metallic, float roughness, vec3 N, vec3 V, vec3 L, out vec3 diffuseOut)
{
    diffuseOut = vec3(0.0);
    // Clamped at both ends. Two unit vectors that line up can give a dot product a hair
    // over 1, and pow of the negative base further down is NaN, which the indirect light
    // and the reflections would read and spread.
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

void main()
{
    float depth = texture(uDepth, vUv).r;
    if (isSkyDepth(depth))
    {
        fragColor = uLightIndex < 0 ? vec4(mhSkyBehind(vUv, uBackground), 1.0) : vec4(0.0);
        return;
    }

    vec4 albedoPacked = texture(uAlbedo, vUv);
    vec4 normalPacked = texture(uNormal, vUv);
    vec3 baseColor = albedoPacked.rgb;
    float metallic = clamp(albedoPacked.a, 0.0, 1.0);
    float roughness = clamp(unpackNormalExtra(normalPacked), 0.04, 1.0);
    vec3 N = unpackNormal(normalPacked);

    vec3 worldPos = mhWorldFromDepthGl(vUv, depth, uInvViewProj);
    vec3 V = normalize(uViewPos - worldPos);

    int lit = uLightIndex;
    vec3 color = vec3(0.0);
    float diffuseLum = 0.0;
    if (lit < 0)
    {
        float occlusion = texture(uOcclusion, vUv).r;
        // One lookup for the ambient light and the reflection.
        float skyVisibility = mhSkyVisibility(worldPos, N);
        vec3 diffuseLit = baseColor * mhSkyAmbient(N, uAmbient, skyVisibility) * (1.0 - metallic) * occlusion;
        color = diffuseLit + reflectionFallback(N, V, baseColor, metallic, roughness, skyVisibility);
        diffuseLum = dot(diffuseLit, vec3(0.2126, 0.7152, 0.0722));
    }
    int count = min(uLightCount, MAX_LIGHTS);
    // lit -2: one pass over the lights of this pixel's cluster. lit >= 0: that one light.
    int lightSteps = (lit >= 0 && lit < count) ? 1 : 0;
    if (lit == -2)
    {
        mhClusterLookup(vec2(vUv.x, 1.0 - vUv.y), worldPos);
        lightSteps = mhClusterLightCount();
    }
    for (int lightStep = 0; lightStep < lightSteps; ++lightStep)
    {
        int i = lit == -2 ? mhClusterLight(lightStep) : lit;
        int type = int(uLightPosType[i].w);
        vec3 L;
        float atten;
        mhLightVector(
            type,
            uLightPosType[i].xyz,
            uLightDirRange[i].xyz,
            uLightDirRange[i].w,
            uLightSpot[i].xy,
            worldPos,
            L,
            atten);
        // Out of range or outside the cone: nothing to add, and no shadow lookup.
        if (atten <= 0.0)
        {
            continue;
        }

        vec3 light = uLightColorIntensity[i].rgb * uLightColorIntensity[i].a;
        float shadow = lightShadow(i, worldPos, N, L);
        vec3 diffuseTerm = vec3(0.0);
        vec3 brdf = disneyBrdf(baseColor, metallic, roughness, N, V, L, diffuseTerm);
        color += brdf * light * atten * shadow;
        diffuseLum += dot(diffuseTerm * light * atten * shadow, vec3(0.2126, 0.7152, 0.0722));
    }

    fragColor = vec4(color, diffuseLum);
}
