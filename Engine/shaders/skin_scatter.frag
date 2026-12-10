#version 330 core

in vec2 vUv;

uniform sampler2D uLit;
uniform sampler2D uDepth;

out vec4 fragColor;

#include "skin_scatter.glsl"

void main()
{
    fragColor = vec4(skinScatter(vUv), 0.0);
}
