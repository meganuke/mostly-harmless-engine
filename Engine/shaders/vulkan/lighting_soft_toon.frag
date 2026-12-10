#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"

const int MAX_LIGHTS = 512;
const int MAX_SHADOW_LIGHTS = 16;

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
    // The scene's settings for this style (SoftToon.h).
    vec4 style[4];
} uFrame;
#define MH_STYLE(i) uFrame.style[i]
#define MH_SHADOW_MATRIX(i) uFrame.shadowMatrix[i]
#define MH_SHADOW_TILE(i) uFrame.shadowTile[i]
#define MH_SHADOW_PHASE uFrame.shadowParams.x
#define MH_SKY(i) uFrame.sky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
layout(set = 1, binding = 11) uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube
#define MH_SKY_WORLD(uv, depth) mhWorldFromDepthVk(uv, depth, uFrame.invViewProj)
#include "sky.glsl"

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



#include "soft_toon.glsl"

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
    vec3 albedo = albedoPacked.rgb;
    float specular = clamp(albedoPacked.a, 0.0, 1.0);
    // The material's Cel: the value the Toon style reads as its rim.
    float cel = clamp(1.0 - unpackNormalExtra(normalPacked), 0.0, 1.0);
    vec3 N = unpackNormal(normalPacked);

    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);

    float occlusion = texture(uOcclusion, gUv).r;
    vec3 color = lit < 0 ? albedo * mhSkyAmbient(N, uFrame.ambient.rgb, mhSkyVisibility(worldPos, N)) * occlusion : vec3(0.0);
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
        color += softToonLight(albedo, specular, cel, N, V, L, shadow, type == 1) * light * atten;
    }

    if (lit < 0)
    {
        color += albedo * softToonRim(N, V, cel);
    }

    fragColor = vec4(color, 1.0);
}
