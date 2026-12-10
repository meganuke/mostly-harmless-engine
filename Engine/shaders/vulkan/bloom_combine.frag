#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uBloom;
layout(push_constant) uniform BloomPC
{
    vec4 params0;
    vec4 params1; // clamp, strength, unused, flipY
} pc;

vec2 sampleUv(vec2 uv)
{
    return (pc.params1.w > 0.5) ? vec2(uv.x, 1.0 - uv.y) : uv;
}

void main()
{
    vec3 bloom = max(texture(uBloom, sampleUv(vUv)).rgb, vec3(0.0));
    fragColor = vec4(bloom * pc.params1.y, 1.0);
}
