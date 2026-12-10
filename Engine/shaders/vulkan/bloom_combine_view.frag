#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

// Same Y flip as the prefilter, so the glow adds onto the HDR texels it came from.

layout(std140, set = 0, binding = 0) uniform BloomBlock
{
    vec4 params0;
    vec4 params1; // clamp, strength, unused, unused
} uBloom;

layout(set = 0, binding = 1) uniform sampler2D uSource;

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    vec3 bloom = max(texture(uSource, uv).rgb, vec3(0.0));
    fragColor = vec4(bloom * uBloom.params1.y, 1.0);
}
