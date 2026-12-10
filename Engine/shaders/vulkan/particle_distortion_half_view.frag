#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's heat haze at half resolution, as particle_distortion_half.frag: it bends the half
// copy of the lit picture (half_scene_view.frag), whose rows run as the half target's, so the
// fragment's own pixel times invResolution (the half size, set by halfResPass) is its uv, and
// +G takes from V as in particle_distortion_view.frag. The scene sample is already fogged.
// Alpha and additive pipelines share it.

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec3 vFogPos;
layout(location = 0) out vec4 fragColor;

#include "transparent_block.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 2) uniform sampler2D uScene;
#include "half_view.glsl"

void main()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    float cover = halfCoverage();
    float mask = clamp(texel.a * vColor.a, 0.0, 1.0) * cover;
    vec2 offset = (texel.rg * 2.0 - 1.0) * mask * 0.04;
    vec2 uv = gl_FragCoord.xy * u.invResolution + vec2(offset.x, -offset.y);
    uv = clamp(uv, vec2(0.0), vec2(1.0));
    vec3 warped = textureLod(uScene, uv, 0.0).rgb;
    fragColor = vec4(warped * vColor.rgb * mask, mask);
}
