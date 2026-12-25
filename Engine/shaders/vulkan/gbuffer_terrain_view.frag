#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"

layout(location = 0) in vec3 vN;
layout(location = 1) in vec3 vWorldPos;
layout(location = 2) in float vLocalY;
layout(location = 3) in vec4 vPaint;

layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec3 outNormal;
// The depth colour: red the depth, green 1 on skin (gbuffer_cube.frag), which terrain is not.
layout(location = 2) out vec2 outDepth;

// Same block as the vertex shader. grass/dirt/rock/snow are the four layer albedos.
layout(std140, set = 0, binding = 0) uniform TerrainBlock
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 terrain0; // maxHeight, worldTiling, heightDirtStart, heightRockStart
    vec4 terrain1; // heightSnowStart, slopeStart, slopeFull, triplanarStrength
} u;

layout(set = 0, binding = 1) uniform sampler2D uGrass;
layout(set = 0, binding = 2) uniform sampler2D uDirt;
layout(set = 0, binding = 3) uniform sampler2D uRock;
layout(set = 0, binding = 4) uniform sampler2D uSnow;

// Samples stay in main. A branch on slope would make textureSample non-uniform.
vec3 mixLayer(vec3 cXZ, vec3 cZY, vec3 cXY, vec3 n, float triStrength, float slope)
{
    float t = clamp(triStrength, 0.0, 1.0) * smoothstep(0.35, 0.80, slope);
    vec3 an = abs(n);
    an = pow(an, vec3(4.0));
    float sum = an.x + an.y + an.z;
    an = (sum > 1e-5) ? (an / sum) : vec3(0.0, 1.0, 0.0);
    vec3 tri = cZY * an.x + cXZ * an.y + cXY * an.z;
    return mix(cXZ, tri, t);
}

void main()
{
    vec3 N = normalize(vN);
    float maxH = max(u.terrain0.x, 1e-3);
    // No blend by height on a terrain whose noise has none (terrain_blend.glsl).
    float height01 = u.terrain0.x > 0.0 ? clamp(vLocalY / maxH, 0.0, 1.0) : 0.0;
    float slope = 1.0 - clamp(dot(N, vec3(0.0, 1.0, 0.0)), 0.0, 1.0);
    float tiling = max(u.terrain0.y, 1e-4);
    float soft = 0.08;
    float wGrass = 1.0 - smoothstep(u.terrain0.z - soft, u.terrain0.z + soft, height01);
    float wSnow = smoothstep(u.terrain1.x - soft, u.terrain1.x + soft, height01);
    float wRock = smoothstep(u.terrain0.w - soft, u.terrain0.w + soft, height01) * (1.0 - wSnow);
    float wDirt = max(0.0, 1.0 - wGrass - wRock - wSnow);
    float slopeW = smoothstep(u.terrain1.y, max(u.terrain1.z, u.terrain1.y + 1e-3), slope);
    wRock = max(wRock, slopeW);
    wGrass *= (1.0 - slopeW * 0.85);
    wDirt *= (1.0 - slopeW * 0.50);
    wSnow *= (1.0 - slopeW * 0.35);
    float sum = wGrass + wDirt + wRock + wSnow;
    if (sum < 1e-5)
    {
        wDirt = 1.0;
        sum = 1.0;
    }
    wGrass /= sum;
    wDirt /= sum;
    wRock /= sum;
    wSnow /= sum;

    // What was painted there goes over the blend (terrain_blend.glsl says how it is kept).
    float painted = clamp(1.0 - vPaint.a, 0.0, 1.0);
    vec3 named = clamp(vec3(1.0) - vPaint.rgb, 0.0, 1.0);
    float given = named.x + named.y + named.z;
    named *= min(1.0, painted / max(given, 1e-5));
    vec4 coat = vec4(named, painted - min(given, painted));
    wGrass = wGrass * (1.0 - painted) + coat.x;
    wDirt = wDirt * (1.0 - painted) + coat.y;
    wRock = wRock * (1.0 - painted) + coat.z;
    wSnow = wSnow * (1.0 - painted) + coat.w;

    vec3 c0 = mixLayer(
        texture(uGrass, vWorldPos.xz * tiling).rgb,
        texture(uGrass, vWorldPos.zy * tiling).rgb,
        texture(uGrass, vWorldPos.xy * tiling).rgb,
        N, u.terrain1.w, slope);
    vec3 c1 = mixLayer(
        texture(uDirt, vWorldPos.xz * tiling).rgb,
        texture(uDirt, vWorldPos.zy * tiling).rgb,
        texture(uDirt, vWorldPos.xy * tiling).rgb,
        N, u.terrain1.w, slope);
    vec3 c2 = mixLayer(
        texture(uRock, vWorldPos.xz * tiling).rgb,
        texture(uRock, vWorldPos.zy * tiling).rgb,
        texture(uRock, vWorldPos.xy * tiling).rgb,
        N, u.terrain1.w, slope);
    vec3 c3 = mixLayer(
        texture(uSnow, vWorldPos.xz * tiling).rgb,
        texture(uSnow, vWorldPos.zy * tiling).rgb,
        texture(uSnow, vWorldPos.xy * tiling).rgb,
        N, u.terrain1.w, slope);
    vec3 blended = (c0 * wGrass + c1 * wDirt + c2 * wRock + c3 * wSnow) * u.color.rgb;
    outAlbedo = vec4(blended, 0.0);
    outNormal = packNormal(N, 1.0).xyz;
    outDepth = vec2(gl_FragCoord.z, 0.0);
}
