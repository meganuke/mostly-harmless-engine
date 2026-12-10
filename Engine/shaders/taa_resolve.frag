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
// The jitter of this frame as a shift of uv. Read only under render scale.
uniform vec2 uJitterUv;

out vec4 fragColor;

#include "temporal_resolve.glsl"
#include "taa_resolve.glsl"

void main()
{
    fragColor = taaResolve(
        uCurrent, uHistory, uDepth, uVelocity, vUv, uInvViewProj, uPrevViewProj, uHistoryValid, uVelocityValid, uJitterUv, 0);
}
