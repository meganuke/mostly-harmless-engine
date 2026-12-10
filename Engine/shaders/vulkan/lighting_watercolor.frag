#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "gt_tonemap.glsl"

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
    // The scene's settings for this style (Watercolor.h).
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

#include "directional_cascade.glsl"

#include "cube_shadow.glsl"

#include "light_shadow_vulkan.glsl"
#define MH_SKY_VULKAN_DEPTH true
#include "sky_visibility.glsl"



#include "watercolor.glsl"


// How far the albedo around this pixel is from its own: 0 inside a wash.
float albedoStep(vec2 uv, vec3 albedo)
{
    vec2 size = vec2(textureSize(uAlbedo, 0));
    vec2 reach = 2.0 * max(size.y / 1080.0, 1.0) / size;
    float gap = distance(texture(uAlbedo, uv + vec2(reach.x, 0.0)).rgb, albedo);
    gap = max(gap, distance(texture(uAlbedo, uv - vec2(reach.x, 0.0)).rgb, albedo));
    gap = max(gap, distance(texture(uAlbedo, uv + vec2(0.0, reach.y)).rgb, albedo));
    gap = max(gap, distance(texture(uAlbedo, uv - vec2(0.0, reach.y)).rgb, albedo));
    return gap;
}

float outlineEdge(vec2 center, float depth, vec3 N, float outline)
{
    if (outline < 0.01)
    {
        return 0.0;
    }
    vec2 size = vec2(textureSize(uDepth, 0));
    vec2 reach = outlineWidth(size, outline) / size;
    int rings = outlineRings(size);
    float depthLine = 0.0;
    float normalEdge = 0.0;
    vec2 dirs[4] = vec2[](vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0));
    // Ring by ring out to the width of the line. Taps at the full width alone step over
    // whatever is thinner than the line, and a wide line would come out hollow.
    for (int ring = 1; ring <= rings; ++ring)
    {
        vec2 at = reach * (float(ring) / float(rings));
        vec4 taps = vec4(depth);
        for (int i = 0; i < 4; ++i)
        {
            vec2 uv = center + dirs[i] * at;
            float dN = texture(uDepth, uv).r;
            vec3 nN = unpackNormal(texture(uNormal, uv));
            taps[i] = dN;
            if (!isSkyDepth(depth) && !isSkyDepth(dN))
            {
                normalEdge = max(normalEdge, 1.0 - max(dot(N, nN), 0.0));
            }
        }
        depthLine = max(depthLine, outlineDepthLine(depth, taps));
    }
    float normalLine = smoothstep(0.2, 0.5, normalEdge);
    return max(depthLine, normalLine) * outlineStrength(outline);
}




void main()
{
    vec2 size = vec2(textureSize(uDepth, 0));
    // Every read of the picture goes through the wavering hand. The sheet and the pencil do not.
    // The object under this pixel: it wavers its own way and is drawn again at its own moment.
    float key = texture(uAlbedo, vec2(vUv.x, 1.0 - vUv.y)).a;
    float moment = watercolorMoment(uFrame.lightCount.y, key);
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y) + watercolorWobble(vUv, size, moment, key);
    float depth = texture(uDepth, gUv).r;
    vec4 normalPacked = texture(uNormal, gUv);
    vec3 N = isSkyDepth(depth) ? vec3(0.0, 0.0, 1.0) : unpackNormal(normalPacked);
    float outline = isSkyDepth(depth) ? 1.0 : clamp(unpackNormalExtra(normalPacked), 0.0, 1.0);
    float edge = outlineEdge(gUv, depth, N, outline) * outlinePressure(vUv, size, moment);

    if (isSkyDepth(depth))
    {
        vec3 skyDir = mhSkyRay(MH_SKY_WORLD(gUv, 0.75), MH_SKY_WORLD(gUv, 0.25));
        vec3 bg = watercolorBackdrop(vUv, size, mhSkyBehind(gUv, uFrame.background.xyz), skyDir, uFrame.lightCount.y, edge);
        fragColor = vec4(gtTonemapInverse(bg), 1.0);
        return;
    }

    vec3 albedo = texture(uAlbedo, gUv).rgb;
    float washEdge = albedoStep(gUv, albedo);

    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);

    float occlusion = texture(uOcclusion, gUv).r;
    vec3 color = albedo * mhSkyAmbient(N, uFrame.ambient.rgb, mhSkyVisibility(worldPos, N)) * 1.15 * occlusion;
    // Only the lights of this pixel's cluster.
    mhClusterLookup(gUv, worldPos);
    float brush = pencilBrush(worldPos);
    float shadeSum = 0.0;
    float shadeWeight = 0.0;
    float castSum = 0.0;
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
        float shadow = lightShadow(i, worldPos, N, L);
        float tone = watercolorTone(dot(N, L), shadow, brush);
        vec3 H = normalize(L + V);
        float spec = pow(max(dot(N, H), 0.0), 72.0) * max(dot(N, L), 0.0) * shadow * 0.035;
        color += (albedo * watercolorWash(tone) + vec3(spec)) * light * atten;
        // How much of the light that gets here is held back: that is where the pencil goes.
        float weight = dot(light, vec3(0.299, 0.587, 0.114)) * atten;
        shadeSum += (1.0 - tone) * weight;
        shadeWeight += weight;
        castSum += watercolorCastEdge(dot(N, L), shadow) * weight;
    }

    float shade = shadeWeight > 0.0 ? shadeSum / shadeWeight : 0.0;
    float castEdge = shadeWeight > 0.0 ? castSum / shadeWeight : 0.0;
    float fade = watercolorFade(length(uFrame.viewPos.xyz - worldPos));

    // The encode matches the output curve.
    vec3 display = watercolorPicture(color, vUv, size, shade, castEdge, washEdge, fade, occlusion, moment, edge);
    fragColor = vec4(gtTonemapInverse(display), 1.0);
}
