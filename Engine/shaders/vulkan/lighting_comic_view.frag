#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "scene_light_frame.glsl"

// comicShade and comicLight match lighting_comic.frag. Neighbor samples and
// the cascade taps are taken before the sky test. The first directional
// reads the three cascades.

// The scene's Comic settings (Comic.h), in the style block.
#define kInk MH_STYLE(1).rgb
#include "comic_style.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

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
    float neighborDepth[8];
    vec3 neighborNormal[8];
    for (int i = 0; i < 8; ++i)
    {
        vec2 uv = center + dirs[i] * texel * width;
        neighborDepth[i] = texture(uDepth, uv).r;
        neighborNormal[i] = unpackNormal(texture(uNormal, uv));
    }
    for (int i = 0; i < 8; ++i)
    {
        float dN = neighborDepth[i];
        depthEdge = max(depthEdge, abs(dN - depth));
        depthLow = min(depthLow, dN);
        depthHigh = max(depthHigh, dN);
        if (!isSkyDepth(depth) && !isSkyDepth(dN))
        {
            vec3 nN = neighborNormal[i];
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

void mhLightMain()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    vec4 normalPacked = texture(uNormal, gUv);
    vec4 albedoPacked = texture(uAlbedo, gUv);
    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    mhPrepareCascades(worldPos);
    vec3 N = isSkyDepth(depth) ? vec3(0.0, 0.0, 1.0) : unpackNormal(normalPacked);
    float ink = isSkyDepth(depth) ? 1.0 : clamp(unpackNormalExtra(normalPacked), 0.0, 1.0);
    float depthLow;
    float depthHigh;
    float edge = inkEdge(gUv, depth, N, ink, depthLow, depthHigh);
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
            fragColor = vec4(kInk, 1.0);
            return;
        }
    }
    if (isSkyDepth(depth))
    {
        fragColor = vec4(mix(mhSkyBehind(gUv, uFrame.background.xyz), kInk, inked), 1.0);
        return;
    }

    vec3 albedo = albedoPacked.rgb;
    float specular = clamp(albedoPacked.a, 0.0, 1.0);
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
        color += comicLight(albedo, specular, N, V, L, shadow) * light * atten;
    }
    fragColor = vec4(mix(color, kInk, inked), 1.0);
}

// The scene's fog over what this pass wrote (scene_light_frame.glsl).
void main()
{
    mhLightMain();
    fragColor.rgb = mhSceneFog(vUv, fragColor.rgb);
}
