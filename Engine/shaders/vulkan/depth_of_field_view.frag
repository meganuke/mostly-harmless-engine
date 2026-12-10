#version 450
#extension GL_GOOGLE_include_directive : require
// The camera's depth of field for WebGPU (depth_of_field.glsl).

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(std140, set = 0, binding = 0) uniform Focus
{
    vec4 focus;
    // xy: one over the size of the target. zw: metres along the view =
    // 1 / (z * depth + w) (Render/DepthOfField.h).
    vec4 invResolution;
    // x: DepthOfFieldSettings::nearBlurRange.
    vec4 lens;
} u;

// Two bindings apart: the WGSL compile puts each sampler right after its texture.
layout(set = 0, binding = 1) uniform sampler2D uHdr;
layout(set = 0, binding = 3) uniform sampler2D uDepth;

// The taps are read in a loop, where WGSL takes no implicit level: level 0 by name.
#define MH_DOF_COLOR(tex, uv) textureLod(tex, uv, 0.0)

// Metres along the view to what this pixel shows. The sky is as far as anything gets.
// uv is a place in the lit picture, whose rows run the other way from the G-buffer's.
float mhDofDistance(vec2 uv)
{
    float depth = textureLod(uDepth, vec2(uv.x, 1.0 - uv.y), 0.0).r;
    // Reverse-Z: the clear is 0, which is the sky.
    if (depth <= 0.0001)
    {
        return 1.0e6;
    }
    return 1.0 / max(u.invResolution.z * depth + u.invResolution.w, 1.0e-6);
}

#include "depth_of_field.glsl"

void main()
{
    // The target keeps the rows of the lit picture, so the tonemap reads it as it reads that.
    fragColor = vec4(mhDepthOfField(uHdr, vUv, u.invResolution.xy, u.focus, u.lens.x), 1.0);
}
