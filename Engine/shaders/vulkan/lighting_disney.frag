#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"

const int MAX_LIGHTS = 512;
const int MAX_SHADOW_LIGHTS = 16;
const float kPi = 3.14159265;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
    vec4 lightPosType[MAX_LIGHTS];
    vec4 lightColorIntensity[MAX_LIGHTS];
    vec4 lightDirRange[MAX_LIGHTS];
    vec4 lightSpot[MAX_LIGHTS];
    vec4 lightShadow[MAX_LIGHTS];
    mat4 shadowMatrix[MAX_SHADOW_LIGHTS * 6];
    // The scene sky (Sky.h, sky.glsl).
    vec4 sky[20];
    // The tile of each shadow map in the atlas (Render/ShadowAtlas.h): xy corner, zw size,
    // in atlas uv. zw 0: no map. Indexed like shadowMatrix.
    vec4 shadowTile[MAX_SHADOW_LIGHTS * 6];
    // x: the number of the frame that turns the shadow filter under TAA, 0 without it.
    vec4 shadowParams;
} uFrame;
#define MH_SHADOW_MATRIX(i) uFrame.shadowMatrix[i]
#define MH_SHADOW_TILE(i) uFrame.shadowTile[i]
#define MH_SHADOW_PHASE uFrame.shadowParams.x
#define MH_SKY(i) uFrame.sky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
layout(set = 1, binding = 11) uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube
#define MH_SKY_WORLD(uv, depth) mhWorldFromDepthVk(uv, depth, uFrame.invViewProj)
#include "sky.glsl"
#include "reflection_fallback.glsl"

// The clustered light grid (LightClusters.h).
layout(std430, set = 0, binding = 1) readonly buffer LightClusters
{
    uint words[];
} uClusters;
#define MH_CLUSTER_WORD(index) uClusters.words[index]
#include "light_clusters.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 3) uniform sampler2DShadow uShadowAtlas;
layout(set = 1, binding = 4) uniform sampler2D uShadowMask;
layout(set = 1, binding = 7) uniform sampler2D uOcclusion;

layout(push_constant) uniform LightDraw
{
    ivec4 lightIndex;
} uLightDraw;

#include "directional_cascade.glsl"

#include "cube_shadow.glsl"

#include "light_shadow_vulkan.glsl"
#define MH_SKY_VULKAN_DEPTH true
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
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    int lit = uLightDraw.lightIndex.x;
    if (isSkyDepth(depth))
    {
        fragColor = lit < 0 ? vec4(mhSkyBehind(gUv, uFrame.background.xyz), 1.0) : vec4(0.0);
        return;
    }

    vec4 albedoPacked = texture(uAlbedo, gUv);
    vec4 normalPacked = texture(uNormal, gUv);
    vec3 baseColor = albedoPacked.rgb;
    float metallic = clamp(albedoPacked.a, 0.0, 1.0);
    float roughness = clamp(unpackNormalExtra(normalPacked), 0.04, 1.0);
    vec3 N = unpackNormal(normalPacked);

    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);

    vec3 color = vec3(0.0);
    float diffuseLum = 0.0;
    if (lit < 0)
    {
        float occlusion = texture(uOcclusion, gUv).r;
        // One lookup for the ambient light and the reflection.
        float skyVisibility = mhSkyVisibility(worldPos, N);
        vec3 diffuseLit = baseColor * mhSkyAmbient(N, uFrame.ambient.rgb, skyVisibility) * (1.0 - metallic) * occlusion;
        color = diffuseLit + reflectionFallback(N, V, baseColor, metallic, roughness, skyVisibility);
        diffuseLum = dot(diffuseLit, vec3(0.2126, 0.7152, 0.0722));
    }
    int count = min(int(uFrame.lightCount.x), MAX_LIGHTS);
    // lit -2: one pass over the lights of this pixel's cluster. lit >= 0: that one light.
    int lightSteps = (lit >= 0 && lit < count) ? 1 : 0;
    if (lit == -2)
    {
        mhClusterLookup(gUv, worldPos);
        lightSteps = mhClusterLightCount();
    }
    for (int lightStep = 0; lightStep < lightSteps; ++lightStep)
    {
        int i = lit == -2 ? mhClusterLight(lightStep) : lit;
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
        float shadow = lightShadow(i, worldPos, N, L);
        vec3 diffuseTerm = vec3(0.0);
        vec3 brdf = disneyBrdf(baseColor, metallic, roughness, N, V, L, diffuseTerm);
        color += brdf * light * atten * shadow;
        diffuseLum += dot(diffuseTerm * light * atten * shadow, vec3(0.2126, 0.7152, 0.0722));
    }

    fragColor = vec4(color, diffuseLum);
}
