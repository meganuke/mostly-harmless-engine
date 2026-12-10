#version 450
#extension GL_GOOGLE_include_directive : require
#include "world_from_depth.glsl"

// Reactive fog layer (Vulkan). The column pass already worked out, for each spot of the fog
// floor, how high the fog stands, the light reaching it and an opacity factor. A layer is
// covered where it lies below that height; lower layers sit in the fog's own shade. It fades
// softly where it meets the ground, props and characters.

const int MAX_LIGHTS = 512;
const int MAX_SHADOW_LIGHTS = 16;

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vField;
layout(location = 2) in float vLayer;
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
} uFrame;

layout(set = 1, binding = 1) uniform sampler2D uColumnLight;
layout(set = 1, binding = 2) uniform sampler2D uColumnOpacity;
layout(set = 1, binding = 3) uniform sampler2D uDepth;

layout(push_constant) uniform FogPush
{
    mat4 model;
    mat4 viewProj;
    vec4 extents; // xyz half extents, w fog height
    vec4 noise;   // layer pass: xy inverse target size
    vec4 field;   // xy field texel, z layer alpha, w 1 = draw top layer first
    vec4 color;   // rgb fog color, w layer count
} uFog;

void main()
{
    float opacity = texture(uColumnOpacity, vField).r;
    vec4 column = texture(uColumnLight, vField);
    float fill = column.a;
    // Covered below the fog top, with a soft rolling edge.
    float cover = 1.0 - smoothstep(fill - 0.35, fill + 0.05, vLayer);
    // Denser low down, thinner near the top.
    float profile = mix(1.2, 0.5, vLayer);
    float alpha = uFog.field.z * cover * profile * opacity;
    if (alpha <= 0.002)
    {
        discard;
    }

    // Soft contact with whatever is behind. gl_FragCoord and the depth image both have the top
    // row first; the depth is full resolution even though the fog draws at half.
    vec2 uv = gl_FragCoord.xy * uFog.noise.xy;
    vec3 viewPos = uFrame.viewPos.xyz;
    float fragDist = length(vWorld - viewPos);
    float depth = texture(uDepth, uv).r;
    if (depth > 0.0001)
    {
        vec3 scenePos = mhWorldFromDepthVk(uv, depth, uFrame.invViewProj);
        float gap = length(scenePos - viewPos) - fragDist;
        if (gap <= 0.0)
        {
            discard;
        }
        alpha *= clamp(gap / max(uFog.extents.w * 0.6, 0.05), 0.0, 1.0);
    }
    // No hard layer lines right in front of the camera.
    alpha *= clamp((fragDist - 0.15) / 0.6, 0.0, 1.0);
    if (alpha <= 0.002)
    {
        discard;
    }

    // Deep inside the column the fog sits in its own shade; its top is lit.
    float selfShade = mix(0.35, 1.0, clamp(vLayer / max(fill, 0.05), 0.0, 1.0));
    vec3 color = uFog.color.rgb * (uFrame.ambient.rgb + column.rgb) * selfShade;
    fragColor = vec4(color * alpha, alpha);
}
