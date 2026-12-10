#version 330 core

in vec2 vUv;

uniform sampler2D uColor;

out vec4 fragColor;

#include "temporal_resolve.glsl"
#include "taa_resolve.glsl"

void main()
{
    fragColor = vec4(taaSharpen(uColor, vUv), 1.0);
}
