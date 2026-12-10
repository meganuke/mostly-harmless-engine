#version 330 core
// The camera's depth of field (depth_of_field.glsl).

in vec2 vUv;
uniform sampler2D uHdr;
uniform sampler2D uDepth;
// Metres along the view = 1 / (x * depth + y) (Render/DepthOfField.h).
uniform vec2 uDepthToDistance;
uniform vec4 uFocus;
// DepthOfFieldSettings::nearBlurRange.
uniform float uFocusNear;
uniform vec2 uInvResolution;

out vec4 fragColor;

// Metres along the view to what this pixel shows. The sky is as far as anything gets.
float mhDofDistance(vec2 uv)
{
    float depth = texture(uDepth, uv).r;
    // Reverse-Z: the hardware clear is 0, which is the sky.
    if (depth <= 0.0001)
    {
        return 1.0e6;
    }
    return 1.0 / max(uDepthToDistance.x * depth + uDepthToDistance.y, 1.0e-6);
}

#include "depth_of_field.glsl"

void main()
{
    fragColor = vec4(mhDepthOfField(uHdr, vUv, uInvResolution, uFocus, uFocusNear), 1.0);
}
