#version 400 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"
#include "light_vector.glsl"
#include "gt_tonemap.glsl"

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
uniform vec3 uAmbient;
uniform vec3 uBackground;
uniform vec4 uSky[20];
#define MH_SKY(i) uSky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube
#define MH_SKY_WORLD(uv, depth) mhWorldFromDepthGl(uv, depth, uInvViewProj)
#include "sky.glsl"
uniform float uTime;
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



// The scene's settings for this style (Watercolor.h).
uniform vec4 uStyle[4];
#define MH_STYLE(i) uStyle[i]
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
    // whatever is thinner than the line, and leave a wide line hollow.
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
    float key = texture(uAlbedo, vUv).a;
    float moment = watercolorMoment(uTime, key);
    vec2 uv = vUv + watercolorWobble(vUv, size, moment, key);
    float depth = texture(uDepth, uv).r;
    vec4 normalPacked = texture(uNormal, uv);
    vec3 N = isSkyDepth(depth) ? vec3(0.0, 0.0, 1.0) : unpackNormal(normalPacked);
    float outline = isSkyDepth(depth) ? 1.0 : clamp(unpackNormalExtra(normalPacked), 0.0, 1.0);
    float edge = outlineEdge(uv, depth, N, outline) * outlinePressure(vUv, size, moment);

    if (isSkyDepth(depth))
    {
        vec3 skyDir = mhSkyRay(MH_SKY_WORLD(uv, 0.75), MH_SKY_WORLD(uv, 0.25));
        vec3 bg = watercolorBackdrop(vUv, size, mhSkyBehind(uv, uBackground), skyDir, uTime, edge);
        fragColor = vec4(gtTonemapInverse(bg), 1.0);
        return;
    }

    vec3 albedo = texture(uAlbedo, uv).rgb;
    float washEdge = albedoStep(uv, albedo);

    vec3 worldPos = mhWorldFromDepthGl(uv, depth, uInvViewProj);
    vec3 V = normalize(uViewPos - worldPos);

    float occlusion = texture(uOcclusion, uv).r;
    vec3 color = albedo * mhSkyAmbient(N, uAmbient, mhSkyVisibility(worldPos, N)) * 1.15 * occlusion;
    // Only the lights of this pixel's cluster. The cluster uv grows down the screen.
    mhClusterLookup(vec2(uv.x, 1.0 - uv.y), worldPos);
    float brush = pencilBrush(worldPos);
    float shadeSum = 0.0;
    float shadeWeight = 0.0;
    float castSum = 0.0;
    int count = mhClusterLightCount();
    for (int slot = 0; slot < count; ++slot)
    {
        int i = mhClusterLight(slot);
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
    float fade = watercolorFade(length(uViewPos - worldPos));

    // The encode matches the output curve.
    vec3 display = watercolorPicture(color, vUv, size, shade, castEdge, washEdge, fade, occlusion, moment, edge);
    fragColor = vec4(gtTonemapInverse(display), 1.0);
}
