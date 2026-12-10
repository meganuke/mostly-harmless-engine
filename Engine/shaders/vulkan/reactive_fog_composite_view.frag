#version 450

// Reactive fog (WebGPU): the half-res fog over the HDR image, premultiplied. Both targets are
// drawn with the same clip matrix, so the screen position maps straight across.

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform texture2D uHalfTex;
layout(set = 0, binding = 1) uniform sampler uHalfSampler;

void main()
{
    vec2 halfSize = vec2(textureSize(sampler2D(uHalfTex, uHalfSampler), 0));
    fragColor = texture(sampler2D(uHalfTex, uHalfSampler), gl_FragCoord.xy / (halfSize * 2.0));
}
