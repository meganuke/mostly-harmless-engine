#version 400 core
#include "light_vector.glsl"

// Reactive fog column pass: once per frame, one texel per spot of the fog floor. Everything
// that does not change with height is worked out here (drifting noise, how high the fog
// stands, the normal of its top, lights and shadows), so the stacked layers only read it.
//   out 0: rgb light reaching the fog top (direct + forward scatter), a how high it stands
//   out 1: r opacity factor (noise, thin-fog fade, box edge fade)

#include "light_block.glsl"
#define MAX_SHADOW_LIGHTS 16

in vec2 vUv;

uniform sampler2D uField;
uniform mat4 uModel;
uniform vec3 uViewPos;
uniform vec3 uExtents;
uniform float uFogHeight;
uniform float uNoiseScale;
uniform float uNoiseSpeed;
uniform float uEdgeFade;
uniform float uTime;
uniform vec2 uFieldTexel;

uniform int uLightCount;
uniform sampler2D uShadowMask;
uniform int uShadowMaskIndex;

layout(location = 0) out vec4 outLight;
layout(location = 1) out vec4 outOpacity;

#include "shadow_atlas_gl.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"
// One shadow tap: the result is spread over soft, translucent layers.
#define MH_SHADOW_SOFT(index) 0.0
#include "light_shadow.glsl"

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
    vec3 local = vec3((uv.x * 2.0 - 1.0) * uExtents.x, y, (uv.y * 2.0 - 1.0) * uExtents.z);
    return (uModel * vec4(local, 1.0)).xyz;
}

// How high the fog stands at a field uv (0..1.4 of the fog height), and its noise values.
float fogFill(vec2 uv, out float n1, out float n2, out float density, out float ground)
{
    float drift = uTime * uNoiseSpeed;
    vec2 p = worldAt(uv, 0.0).xz * uNoiseScale;
    n1 = fogFbm(p + vec2(drift, drift * 0.6));
    n2 = fogFbm(p * 1.7 + vec2(-drift * 0.8, drift * 0.4) + 31.7);
    // Random offset of the field lookup: wisps along the parted edges.
    vec4 field = texture(uField, uv + vec2(n1, n2) * uFieldTexel * 4.0);
    density = field.r * 2.0;
    ground = -uExtents.y + field.g * 2.0 * uExtents.y;
    return clamp(density * (0.6 + n2 * 0.9 + n1 * 0.3), 0.0, 1.4);
}

void main()
{
    float n1;
    float n2;
    float density;
    float ground;
    float fill = fogFill(vUv, n1, n2, density, ground);

    vec2 local = (vUv * 2.0 - 1.0) * uExtents.xz;
    vec2 inside = uExtents.xz - abs(local);
    float edge = uEdgeFade > 0.0 ? smoothstep(0.0, uEdgeFade, min(inside.x, inside.y)) : 1.0;
    // Thin fog vanishes instead of lingering as a haze: cleared trails read clearly.
    float opacity = edge * clamp(0.75 + n1 * 0.8, 0.25, 1.4) * smoothstep(0.05, 0.95, density);
    outOpacity = vec4(opacity, 0.0, 0.0, 0.0);
    if (opacity <= 0.0)
    {
        outLight = vec4(0.0, 0.0, 0.0, fill);
        return;
    }

    // Normal of the fog top (ground plus how high the fog stands, noise included), so the
    // billows and the parted channels catch the light.
    float a;
    float b;
    float c;
    float groundX;
    float groundZ;
    float fillX = fogFill(vUv + vec2(uFieldTexel.x, 0.0), a, b, c, groundX);
    float fillZ = fogFill(vUv + vec2(0.0, uFieldTexel.y), a, b, c, groundZ);
    float h0 = ground + fill * uFogHeight;
    float hx = groundX + fillX * uFogHeight;
    float hz = groundZ + fillZ * uFogHeight;
    vec2 cell = 2.0 * uExtents.xz * uFieldTexel;
    vec3 localNormal = normalize(vec3(-(hx - h0) / cell.x, 1.0, -(hz - h0) / cell.y));
    // The fog is not a surface: keep the shading soft.
    vec3 N = normalize(mix(vec3(0.0, 1.0, 0.0), normalize(mat3(uModel) * localNormal), 0.6));

    // Lit at the middle of the fog column.
    vec3 worldPos = worldAt(vUv, ground + 0.5 * max(fill, 0.2) * uFogHeight);
    vec3 V = normalize(uViewPos - worldPos);
    vec3 light = vec3(0.0);
    // One walk per fog texel: the nearest 32, as kPerPixelMaxLights.
    int count = min(uLightCount, 32);
    for (int i = 0; i < count; ++i)
    {
        int type = int(uLightPosType[i].w);
        vec3 L;
        float atten;
        mhLightVector(type, uLightPosType[i].xyz, uLightDirRange[i].xyz, uLightDirRange[i].w, uLightSpot[i].xy,
            worldPos, L, atten);
        if (atten <= 0.0)
        {
            continue;
        }
        // Wrapped diffuse plus a little forward scatter toward the light.
        float wrap = clamp((dot(N, L) + 0.3) / 1.3, 0.0, 1.0);
        float forward = pow(clamp(dot(-V, L), 0.0, 1.0), 6.0) * 0.6;
        float shadow = lightShadow(i, worldPos, vec3(0.0, 1.0, 0.0), L);
        vec3 radiance = uLightColorIntensity[i].rgb * uLightColorIntensity[i].a * atten;
        light += radiance * shadow * (wrap + forward);
    }
    outLight = vec4(light, fill);
}
