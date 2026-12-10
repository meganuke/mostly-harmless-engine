#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SCENE_FRAME_SEPARATE
#include "scene_light_frame.glsl"

// Reactive fog layer (WebGPU). The column pass already worked out, for each spot of the fog
// floor, how high the fog stands, the light reaching it and an opacity factor. A layer is
// covered where it lies below that height; lower layers sit in the fog's own shade. It fades
// softly where it meets the ground, props and characters.

layout(location = 0) in vec3 vWorld;
layout(location = 1) in vec2 vField;
layout(location = 2) in float vLayer;
layout(location = 0) out vec4 fragColor;

layout(std140, set = 1, binding = 0) uniform Fog
{
    mat4 model;
    mat4 viewProj;
    mat4 invViewProj;
    vec4 extents; // xyz half extents, w fog height
    vec4 noise;   // layers: xy inverse target size
    vec4 field;   // xy field texel, z layer alpha, w 1 = draw top layer first
    vec4 color;   // rgb fog color, w layer count
} uFog;
layout(set = 1, binding = 1) uniform texture2D uFieldTex;
layout(set = 1, binding = 2) uniform texture2D uColumnLightTex;
layout(set = 1, binding = 3) uniform texture2D uColumnOpacityTex;
layout(set = 1, binding = 4) uniform sampler uFogLinear;
#define uColumnLight sampler2D(uColumnLightTex, uFogLinear)
#define uColumnOpacity sampler2D(uColumnOpacityTex, uFogLinear)

void main()
{
    float opacity = texture(uColumnOpacity, vField).r;
    vec4 column = texture(uColumnLight, vField);
    // The scene depth, read before any branch (uniform control flow for the samples). The fog
    // draws in the lit picture's clip (vulkanClip, like the transparents), one Y flip from the
    // screenClip G-buffer, so its depth sits on the mirrored row.
    vec2 uv = gl_FragCoord.xy * uFog.noise.xy;
    uv.y = 1.0 - uv.y;
    float depth = texture(MH_SCENE_DEPTH, uv).r;

    float fill = column.a;
    // Covered below the fog top, with a soft rolling edge.
    float cover = 1.0 - smoothstep(fill - 0.35, fill + 0.05, vLayer);
    // Denser low down, thinner near the top.
    float profile = mix(1.2, 0.5, vLayer);
    float alpha = uFog.field.z * cover * profile * opacity;

    // Soft contact with whatever is behind. The scene point is rebuilt from this fragment's
    // own screen position (projected with the matrix it was drawn with) and the stored depth,
    // so it holds whichever way the clip space is flipped.
    vec3 viewPos = uFrame.viewPos.xyz;
    float fragDist = length(vWorld - viewPos);
    if (!isSkyDepth(depth))
    {
        vec4 clip = uFog.viewProj * vec4(vWorld, 1.0);
        vec4 scene = uFog.invViewProj * vec4(clip.xy / clip.w, depth, 1.0);
        float gap = length(scene.xyz / scene.w - viewPos) - fragDist;
        alpha *= gap <= 0.0 ? 0.0 : clamp(gap / max(uFog.extents.w * 0.6, 0.05), 0.0, 1.0);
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
