#version 330 core

in vec2 vUv;
uniform sampler2D uHdr;
uniform sampler2D uVelocity;

out vec4 fragColor;

#include "motion_blur.glsl"

void main()
{
    fragColor = vec4(motionBlur(uHdr, uVelocity, vUv), 1.0);
}
