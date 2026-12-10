#version 330 core

in vec2 vUv;
uniform sampler2D uOverdraw;

out vec4 fragColor;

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
    fragColor = vec4(overdrawHeat(texture(uOverdraw, vUv).r), 1.0);
}
