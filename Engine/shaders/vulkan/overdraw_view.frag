#version 450

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uOverdraw;

vec3 overdrawHeat(float count)
{
    if (count < 0.5)
    {
        return vec3(0.02, 0.02, 0.03);
    }
    if (count < 1.5)
    {
        return vec3(0.15, 0.35, 0.95);
    }
    if (count < 2.5)
    {
        return vec3(0.15, 0.80, 0.25);
    }
    if (count < 4.5)
    {
        return vec3(0.95, 0.85, 0.15);
    }
    return vec3(0.95, 0.15, 0.10);
}

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(overdrawHeat(texture(uOverdraw, uv).r), 1.0);
}
