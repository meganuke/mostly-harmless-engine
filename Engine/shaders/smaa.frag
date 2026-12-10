#version 330 core

in vec2 vUv;
uniform sampler2D uColor;

out vec4 fragColor;

#include "smaa_blend.glsl"

void main()
{
    fragColor = vec4(smaaBlend(uColor, vUv), 1.0);
}
