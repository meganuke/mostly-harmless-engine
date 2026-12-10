#version 450
// WebGPU's half-resolution particles over the lit picture (halfResPass), as half_composite.frag,
// first in the transparent pass: premultiplied, read linear. The half target runs its rows as the
// lit picture does, so this pixel's uv is the half target's.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uHalf;

void main()
{
    fragColor = textureLod(uHalf, vUv, 0.0);
}
