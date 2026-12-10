#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uColor;

#include "smaa_blend.glsl"

void main()
{
    // The color target was written with the same negative viewport as this pass.
    fragColor = vec4(smaaBlend(uColor, vec2(vUv.x, 1.0 - vUv.y)), 1.0);
}
