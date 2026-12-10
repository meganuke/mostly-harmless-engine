#version 330 core

in vec2 vUv;

uniform sampler2D uNormal;
uniform sampler2D uDepth;
uniform sampler2D uLit;
uniform sampler2D uHistory;
uniform sampler2D uAlbedo;
uniform mat4 uInvViewProj;
uniform float uAddPrevious;
uniform float uMetallicInAlpha;
uniform float uDistance;

out vec4 fragColor;

#include "normal_pack.glsl"
uniform sampler2D uBentNormal;
#include "indirect_gi.glsl"

void main()
{
    float depth = textureLod(uDepth, vUv, 0.0).r;
    if (depth <= 0.0001)
    {
        fragColor = vec4(0.0);
        return;
    }
    vec3 gathered = indirectGather(
        vUv, uInvViewProj, uAddPrevious, uMetallicInAlpha, uDistance, 0);
    fragColor = vec4(gathered, depth);
}
