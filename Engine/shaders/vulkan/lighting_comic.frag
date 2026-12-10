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
    // The scene's Comic settings (Comic.h): v[0] shade colour and threshold, v[1] ink
    // colour and line width, v[2].x detail, v[2].y highlight.
    vec4 style[4];
} uFrame;
#define MH_STYLE(i) uFrame.style[i]
#define kInk MH_STYLE(1).rgb
#include "comic_style.glsl"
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



float inkEdge(vec2 center, float depth, vec3 N, float ink, out float depthLow, out float depthHigh)
{
    vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
    // The scene's line width (ComicSettings::line) and detail scale the search and the cutoffs.
    float width = mix(1.0, 2.2, ink) * MH_STYLE(1).w;
    // ComicSettings::lineRelative: the width is that many pixels of a picture 1080 high, so
    // the line is as wide a part of the screen at every resolution.
    if (MH_STYLE(2).w > 0.5)
    {
        width *= float(textureSize(uDepth, 0).y) / 1080.0;
    }
    float detail = max(MH_STYLE(2).x, 0.1);
    float depthEdge = 0.0;
    float normalEdge = 0.0;
    // The nearest and the farthest depth the search met, for the ink's fade with distance.
    depthLow = depth;
    depthHigh = depth;
    // Diagonals sit on the same radius as the cross, so a 45 degree crease stays connected.
    const vec2 dirs[8] = vec2[](
        vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0),
        vec2(0.70710678, 0.70710678), vec2(-0.70710678, 0.70710678),
        vec2(0.70710678, -0.70710678), vec2(-0.70710678, -0.70710678));
    for (int i = 0; i < 8; ++i)
    {
        vec2 uv = center + dirs[i] * texel * width;
        float dN = texture(uDepth, uv).r;
        depthEdge = max(depthEdge, abs(dN - depth));
        depthLow = min(depthLow, dN);
        depthHigh = max(depthHigh, dN);
        if (!isSkyDepth(depth) && !isSkyDepth(dN))
        {
            vec3 nN = unpackNormal(texture(uNormal, uv));
            normalEdge = max(normalEdge, 1.0 - max(dot(N, nN), 0.0));
        }
    }
    float depthLine = step(mix(0.018, 0.006, ink) / detail, depthEdge);
    // Roughness still widens the search. The normal cutoff stays narrow so a dip in that map does not drop the crease.
    float normalLine = step(mix(0.28, 0.14, ink) / detail, normalEdge);
    return max(depthLine, normalLine) * step(0.02, ink) * step(0.001, MH_STYLE(1).w);
}

// The scene's threshold (ComicSettings) splits the light from the shade colour.
vec3 comicShade(float nDotL, float shadow)
{
    float wrap = clamp(nDotL * 0.5 + 0.5, 0.0, 1.0);
    float lit = wrap * mix(0.12, 1.0, shadow);
    if (lit > MH_STYLE(0).w)
    {
        return vec3(1.0);
    }
    return mhComicShadeColour(lit, MH_STYLE(0).w, gl_FragCoord.xy, float(textureSize(uDepth, 0).y));
}

vec3 comicLight(vec3 albedo, float specular, vec3 N, vec3 V, vec3 L, float shadow)
{
    float nDotL = dot(N, L);
    vec3 shade = comicShade(nDotL, shadow);
    vec3 H = normalize(L + V);
    float specMask = step(0.0, nDotL) * shadow;
    float spec = step(0.55, pow(max(dot(N, H), 0.0), mhComicHighlightPower())) * specular * specMask * MH_STYLE(2).y;
    return albedo * shade + vec3(spec);
}

void main()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    vec4 normalPacked = texture(uNormal, gUv);
    vec3 N = isSkyDepth(depth) ? vec3(0.0, 0.0, 1.0) : unpackNormal(normalPacked);
    float ink = isSkyDepth(depth) ? 1.0 : clamp(unpackNormalExtra(normalPacked), 0.0, 1.0);
    float depthLow;
    float depthHigh;
    float edge = inkEdge(gUv, depth, N, ink, depthLow, depthHigh);
    int lit = uLightDraw.lightIndex.x;
    // How much of this pixel is ink: all of it on a line, less where the line is far
    // (ComicSettings::inkFadeStart), by the nearer of the surfaces the line lies between.
    float inked = 0.0;
    if (edge > 0.5)
    {
        inked = 1.0;
        if (mhComicInkFades())
        {
            float metres = 1.0e9;
            if (!isSkyDepth(depthLow))
            {
                metres = min(metres, distance(uFrame.viewPos.xyz, mhWorldFromDepthVk(gUv, depthLow, uFrame.invViewProj)));
            }
            if (!isSkyDepth(depthHigh))
            {
                metres = min(metres, distance(uFrame.viewPos.xyz, mhWorldFromDepthVk(gUv, depthHigh, uFrame.invViewProj)));
            }
            inked = mhComicInkKeep(metres);
        }
        if (inked > 0.999)
        {
            fragColor = lit < 0 ? vec4(kInk, 1.0) : vec4(0.0);
            return;
        }
    }
    if (isSkyDepth(depth))
    {
        fragColor = lit < 0 ? vec4(mix(mhSkyBehind(gUv, uFrame.background.xyz), kInk, inked), 1.0) : vec4(0.0);
        return;
    }

    vec4 albedoPacked = texture(uAlbedo, gUv);
    vec3 albedo = albedoPacked.rgb;
    float specular = clamp(albedoPacked.a, 0.0, 1.0);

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
        color += comicLight(albedo, specular, N, V, L, shadow) * light * atten;
    }

    // A faded line: the ink over the ambient pass, and each light's pass that much less.
    color = lit < 0 ? mix(color, kInk, inked) : color * (1.0 - inked);
    fragColor = vec4(color, 1.0);
}
