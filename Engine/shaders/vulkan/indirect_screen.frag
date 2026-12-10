#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uAlbedo;
layout(set = 0, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 0) uniform sampler2D uLit;

#include "screen_bounce.glsl"

void main()
{
    // Same flip as lighting_disney. The pass uses the negative viewport.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(screenSpaceBounce(uv), 0.0);
}
