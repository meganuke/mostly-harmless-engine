#version 450

// The half-res color was rendered with the flipped viewport, so v=0 is the top.
// This triangle's vUv.y is 1 at the top, matching the other Vulkan fullscreen passes.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uHalf;

void main()
{
    fragColor = texture(uHalf, vec2(vUv.x, 1.0 - vUv.y));
}
