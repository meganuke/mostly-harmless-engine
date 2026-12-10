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



void main()
{
    float depth = texture(uDepth, vUv).r;
    if (isSkyDepth(depth))
    {
        fragColor = uLightIndex < 0 ? vec4(mhSkyBehind(vUv, uBackground), 1.0) : vec4(0.0);
        return;
    }

    vec3 albedo = texture(uAlbedo, vUv).rgb;
    vec3 N = unpackNormal(texture(uNormal, vUv));
    float occlusion = texture(uOcclusion, vUv).r;

    vec3 worldPos = mhWorldFromDepthGl(vUv, depth, uInvViewProj);
    vec3 V = normalize(uViewPos - worldPos);

    int lit = uLightIndex;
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
        float nDotL = max(dot(N, L), 0.0);
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 32.0) * nDotL;
        float shadow = lightShadow(i, worldPos, N, L);
        color += (albedo * light * nDotL + spec * light * 0.35) * atten * shadow;
    }

    fragColor = vec4(color, 1.0);
}
