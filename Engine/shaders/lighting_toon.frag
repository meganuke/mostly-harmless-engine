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
// The scene's Toon settings (Toon.h).
uniform vec4 uStyle[4];
#define MH_STYLE(i) uStyle[i]
#define MH_SKY(i) uSky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube
#define MH_SKY_WORLD(uv, depth) mhWorldFromDepthGl(uv, depth, uInvViewProj)
#include "sky.glsl"
uniform sampler2D uShadowMask;
uniform sampler2D uOcclusion;
uniform int uShadowMaskIndex;

out vec4 fragColor;

#include "shadow_atlas_gl.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"

#include "light_shadow.glsl"
#define MH_SKY_VULKAN_DEPTH false
#include "sky_visibility.glsl"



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
    vec3 albedo = albedoPacked.rgb;
    float specular = clamp(albedoPacked.a, 0.0, 1.0);
    float rimStrength = clamp(1.0 - unpackNormalExtra(normalPacked), 0.0, 1.0);
    vec3 N = unpackNormal(normalPacked);

    vec3 worldPos = mhWorldFromDepthGl(vUv, depth, uInvViewProj);
    vec3 V = normalize(uViewPos - worldPos);

    int lit = uLightIndex;
    float occlusion = texture(uOcclusion, vUv).r;
    vec3 color = lit < 0 ? albedo * mhSkyAmbient(N, uAmbient, mhSkyVisibility(worldPos, N)) * occlusion : vec3(0.0);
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
        color += toonLight(albedo, specular, N, V, L, shadow) * light * atten;
    }

    if (lit < 0)
    {
        float rim = pow(1.0 - clamp(dot(N, V), 0.0, 1.0), max(MH_STYLE(2).z, 0.05)) * rimStrength * MH_STYLE(2).x;
        color += albedo * rim;
    }

    fragColor = vec4(color, 1.0);
}
