#version 330 core

in vec2 vUv;

uniform sampler2D uAlbedo;
uniform sampler2D uLit;
uniform sampler2D uDepth;

out vec4 fragColor;

#include "screen_bounce.glsl"

void main()
{
    fragColor = vec4(screenSpaceBounce(vUv), 0.0);
}
