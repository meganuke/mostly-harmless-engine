#version 400 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

in vec2 vUv;
uniform sampler2D uDepth;
uniform sampler2D uNormal;
uniform sampler2D uContactSrc;
uniform mat4 uInvViewProj;
uniform vec3 uLightTo;

#include "contact_shadow.glsl"

out vec4 fragColor;

void main()
{
    float depth = texture(uDepth, vUv).r;
    float factor = mhContactShadow(vUv, depth, uInvViewProj, uLightTo, 0);
    fragColor = vec4(factor, 0.0, 0.0, 1.0);
}
