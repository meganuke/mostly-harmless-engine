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

// The scene's Comic settings (Comic.h): v[0] shade colour and threshold, v[1] ink colour
// and line width, v[2].x detail, v[2].y highlight.
uniform vec4 uStyle[4];
#define MH_STYLE(i) uStyle[i]
#define kInk MH_STYLE(1).rgb
#include "comic_style.glsl"

#include "shadow_atlas_gl.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"

#include "light_shadow.glsl"
#define MH_SKY_VULKAN_DEPTH false
#include "sky_visibility.glsl"



float inkEdge(float depth, vec3 N, float ink, out float depthLow, out float depthHigh)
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
        vec2 uv = vUv + dirs[i] * texel * width;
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
    float depth = texture(uDepth, vUv).r;
    vec4 normalPacked = texture(uNormal, vUv);
    vec3 N = isSkyDepth(depth) ? vec3(0.0, 0.0, 1.0) : unpackNormal(normalPacked);
    float ink = isSkyDepth(depth) ? 1.0 : clamp(unpackNormalExtra(normalPacked), 0.0, 1.0);
    float depthLow;
    float depthHigh;
    float edge = inkEdge(depth, N, ink, depthLow, depthHigh);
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
                metres = min(metres, distance(uViewPos, mhWorldFromDepthGl(vUv, depthLow, uInvViewProj)));
            }
            if (!isSkyDepth(depthHigh))
            {
                metres = min(metres, distance(uViewPos, mhWorldFromDepthGl(vUv, depthHigh, uInvViewProj)));
            }
            inked = mhComicInkKeep(metres);
        }
        if (inked > 0.999)
        {
            fragColor = uLightIndex < 0 ? vec4(kInk, 1.0) : vec4(0.0);
            return;
        }
    }
    if (isSkyDepth(depth))
    {
        fragColor = uLightIndex < 0 ? vec4(mix(mhSkyBehind(vUv, uBackground), kInk, inked), 1.0) : vec4(0.0);
        return;
    }

    vec4 albedoPacked = texture(uAlbedo, vUv);
    vec3 albedo = albedoPacked.rgb;
    float specular = clamp(albedoPacked.a, 0.0, 1.0);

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
        color += comicLight(albedo, specular, N, V, L, shadow) * light * atten;
    }

    // A faded line: the ink over the ambient pass, and each light's pass that much less.
    color = uLightIndex < 0 ? mix(color, kInk, inked) : color * (1.0 - inked);
    fragColor = vec4(color, 1.0);
}
