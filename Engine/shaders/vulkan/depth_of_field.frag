#version 450
#extension GL_GOOGLE_include_directive : require
// The camera's depth of field (depth_of_field.glsl).

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uHdr;
layout(set = 1, binding = 0) uniform sampler2D uDepth;

layout(push_constant) uniform Focus
{
    vec4 focus;
    // xy: one over the size of the target. zw: metres along the view =
    // 1 / (z * depth + w) (Render/DepthOfField.h).
    vec4 invResolution;
    // x: DepthOfFieldSettings::nearBlurRange.
    vec4 lens;
} u;

// Metres along the view to what this pixel shows. The sky is as far as anything gets.
float mhDofDistance(vec2 uv)
{
    float depth = texture(uDepth, uv).r;
    // Reverse-Z: the hardware clear is 0, which is the sky.
    if (depth <= 0.0001)
    {
        return 1.0e6;
    }
    return 1.0 / max(u.invResolution.z * depth + u.invResolution.w, 1.0e-6);
}

#include "depth_of_field.glsl"

void main()
{
    // Same negative viewport as tonemap. One flip for the picture and the depth.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(mhDepthOfField(uHdr, uv, u.invResolution.xy, u.focus, u.lens.x), 1.0);
}
