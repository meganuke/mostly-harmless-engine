#version 450
#extension GL_GOOGLE_include_directive : require
#include "light_vector.glsl"

// Reactive fog column pass (Vulkan): once per frame, one texel per spot of the fog floor.
// Everything that does not change with height is worked out here (drifting noise, how high the
// fog stands, the normal of its top, lights and shadows), so the stacked layers only read it.
// The light target and the opacity target are written in two draws (uFog.field.w):
//   0: rgb light reaching the fog top (direct + forward scatter), a how high it stands
//   1: r opacity factor (noise, thin-fog fade, box edge fade)
// Drawn with an unflipped viewport, so vUv is the texture uv of the target and the field.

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
    // The scene sky. Declared only so the tiles after it land where the buffer has them.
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

layout(set = 1, binding = 0) uniform sampler2D uField;
layout(set = 1, binding = 1) uniform sampler2DShadow uShadowAtlas;

layout(push_constant) uniform FogPush
{
    mat4 model;
    mat4 viewProj;
    vec4 extents; // xyz half extents, w fog height
    vec4 noise;   // x scale, y speed, z edge fade, w time
    vec4 field;   // xy field texel, z layer alpha, w target (0 light, 1 opacity)
    vec4 color;   // rgb fog color, w layer count
} uFog;

#include "directional_cascade.glsl"
#include "cube_shadow.glsl"

vec2 fogHash(vec2 p)
{
    p = vec2(dot(p, vec2(127.1, 311.7)), dot(p, vec2(269.5, 183.3)));
    return -1.0 + 2.0 * fract(sin(p) * 43758.5453);
}

// Gradient noise, roughly -0.7..0.7. Unbounded, so it never shows a seam.
float fogNoise(vec2 p)
{
    vec2 i = floor(p);
    vec2 f = fract(p);
    vec2 u = f * f * (3.0 - 2.0 * f);
    float a = dot(fogHash(i), f);
    float b = dot(fogHash(i + vec2(1.0, 0.0)), f - vec2(1.0, 0.0));
    float c = dot(fogHash(i + vec2(0.0, 1.0)), f - vec2(0.0, 1.0));
    float d = dot(fogHash(i + vec2(1.0, 1.0)), f - vec2(1.0, 1.0));
    return mix(mix(a, b, u.x), mix(c, d, u.x), u.y);
}

float fogFbm(vec2 p)
{
    return fogNoise(p) * 0.55 + fogNoise(p * 2.03 + 17.1) * 0.3 + fogNoise(p * 4.07 - 9.3) * 0.15;
}

vec3 worldAt(vec2 uv, float y)
{
    vec3 local = vec3((uv.x * 2.0 - 1.0) * uFog.extents.x, y, (uv.y * 2.0 - 1.0) * uFog.extents.z);
    return (uFog.model * vec4(local, 1.0)).xyz;
}

// How high the fog stands at a field uv (0..1.4 of the fog height), and its noise values.
float fogFill(vec2 uv, out float n1, out float n2, out float density, out float ground)
{
    float drift = uFog.noise.w * uFog.noise.y;
    vec2 p = worldAt(uv, 0.0).xz * uFog.noise.x;
    n1 = fogFbm(p + vec2(drift, drift * 0.6));
    n2 = fogFbm(p * 1.7 + vec2(-drift * 0.8, drift * 0.4) + 31.7);
    // Random offset of the field lookup: wisps along the parted edges.
    vec4 field = texture(uField, uv + vec2(n1, n2) * uFog.field.xy * 4.0);
    density = field.r * 2.0;
    ground = -uFog.extents.y + field.g * 2.0 * uFog.extents.y;
    return clamp(density * (0.6 + n2 * 0.9 + n1 * 0.3), 0.0, 1.4);
}

// One shadow tap: the result is spread over soft, translucent layers. The screen shadow mask
// is for opaque pixels, so the cascades are always sampled here.
float fogShadow(int i, vec3 worldPos, vec3 L)
{
    if (i >= MAX_SHADOW_LIGHTS || uFrame.lightSpot[i].z < 0.5)
    {
        return 1.0;
    }
    float strength = clamp(uFrame.lightShadow[i].y, 0.0, 1.0);
    if (strength <= 0.0)
    {
        return 1.0;
    }
    vec3 N = vec3(0.0, 1.0, 0.0);
    int type = int(uFrame.lightPosType[i].w);
    int slot = int(uFrame.lightShadow[i].w);
    float quality = uFrame.lightShadow[i].z;
    float lit = 1.0;
    if (slot < 0)
    {
        return 1.0;
    }
    if (type == 1)
    {
        lit = directionalCascadeShadow(slot * 6, 0.0, quality, worldPos, N, L, true);
    }
    else if (type == 0)
    {
        lit = mhCubeShadow(
            worldPos, N, L, uFrame.lightPosType[i].xyz, uFrame.lightDirRange[i].w, 0.0, quality, slot * 6);
    }
    else
    {
        lit = spotProjectiveShadow(
            MH_SHADOW_MATRIX(slot * 6), MH_SHADOW_TILE(slot * 6), 0.0, quality, worldPos, N, L, true);
    }
    return mix(1.0, lit, strength);
}

void main()
{
    float n1;
    float n2;
    float density;
    float ground;
    float fill = fogFill(vUv, n1, n2, density, ground);

    if (uFog.field.w > 0.5)
    {
        vec2 local = (vUv * 2.0 - 1.0) * uFog.extents.xz;
        vec2 inside = uFog.extents.xz - abs(local);
        float edgeFade = uFog.noise.z;
        float edge = edgeFade > 0.0 ? smoothstep(0.0, edgeFade, min(inside.x, inside.y)) : 1.0;
        // Thin fog vanishes instead of lingering as a haze: cleared trails read clearly.
        float opacity = edge * clamp(0.75 + n1 * 0.8, 0.25, 1.4) * smoothstep(0.05, 0.95, density);
        fragColor = vec4(opacity, 0.0, 0.0, 0.0);
        return;
    }

    // Normal of the fog top (ground plus how high the fog stands, noise included), so the
    // billows and the parted channels catch the light.
    float a;
    float b;
    float c;
    float groundX;
    float groundZ;
    float fillX = fogFill(vUv + vec2(uFog.field.x, 0.0), a, b, c, groundX);
    float fillZ = fogFill(vUv + vec2(0.0, uFog.field.y), a, b, c, groundZ);
    float fogHeight = uFog.extents.w;
    float h0 = ground + fill * fogHeight;
    float hx = groundX + fillX * fogHeight;
    float hz = groundZ + fillZ * fogHeight;
    vec2 cell = 2.0 * uFog.extents.xz * uFog.field.xy;
    vec3 localNormal = normalize(vec3(-(hx - h0) / cell.x, 1.0, -(hz - h0) / cell.y));
    // The fog is not a surface: keep the shading soft.
    vec3 N = normalize(mix(vec3(0.0, 1.0, 0.0), normalize(mat3(uFog.model) * localNormal), 0.6));

    // Lit at the middle of the fog column.
    vec3 worldPos = worldAt(vUv, ground + 0.5 * max(fill, 0.2) * fogHeight);
    vec3 V = normalize(uFrame.viewPos.xyz - worldPos);
    vec3 light = vec3(0.0);
    // One walk per fog texel: the nearest 32, as kPerPixelMaxLights.
    int count = min(int(uFrame.lightCount.x), 32);
    for (int i = 0; i < count; ++i)
    {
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
        if (atten <= 0.0)
        {
            continue;
        }
        // Wrapped diffuse plus a little forward scatter toward the light.
        float wrap = clamp((dot(N, L) + 0.3) / 1.3, 0.0, 1.0);
        float forward = pow(clamp(dot(-V, L), 0.0, 1.0), 6.0) * 0.6;
        float shadow = fogShadow(i, worldPos, L);
        vec3 radiance = uFrame.lightColorIntensity[i].rgb * uFrame.lightColorIntensity[i].a * atten;
        light += radiance * shadow * (wrap + forward);
    }
    fragColor = vec4(light, fill);
}
