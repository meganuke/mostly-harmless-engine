#version 450
#extension GL_GOOGLE_include_directive : require

layout(origin_upper_left) in vec4 gl_FragCoord;

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uScene;
layout(set = 1, binding = 2) uniform sampler2D uMinMax;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec2 invResolution;
} u;

#include "half_coverage.glsl"

void main()
{
    float cover = halfCoverage();
    vec4 texel = texture(uAlbedo, vTexCoord);
    float mask = clamp(texel.a * vColor.a, 0.0, 1.0) * cover;
    vec2 offset = (texel.rg * 2.0 - 1.0) * mask * 0.04;
    vec2 uv = gl_FragCoord.xy * u.invResolution + vec2(offset.x, -offset.y);
    uv = clamp(uv, vec2(0.0), vec2(1.0));
    vec3 warped = texture(uScene, uv).rgb;
    fragColor = vec4(warped * vColor.rgb * mask, mask);
}
