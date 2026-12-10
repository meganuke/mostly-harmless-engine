#version 330 core

in vec2 vUv;

uniform sampler2D uCurrent;
uniform sampler2D uHistory;
uniform sampler2D uDepth;
uniform sampler2D uVelocity;
uniform mat4 uInvViewProj;
uniform mat4 uPrevViewProj;
uniform float uHistoryValid;
uniform float uVelocityValid;

out vec4 fragColor;

#include "temporal_resolve.glsl"

void main()
{
    fragColor = vec4(
        temporalResolve(
            uCurrent, uHistory, uDepth, uVelocity, vUv, uInvViewProj, uPrevViewProj, uHistoryValid, uVelocityValid, 0),
        1.0);
}
