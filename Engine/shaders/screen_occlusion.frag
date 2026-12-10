#version 400 core
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

in vec2 vUv;
uniform sampler2D uDepth;
uniform sampler2D uNormal;
uniform mat4 uInvViewProj;
uniform int uAoMode;
uniform int uCavity;

#include "screen_occlusion.glsl"

layout(location = 0) out vec4 fragOcc;
layout(location = 1) out vec4 fragBent;

void main()
{
    float depth = texture(uDepth, vUv).r;
    float occlusion = 1.0;
    vec3 bent = vec3(0.0);
    if (!mhSkyDepth(depth))
    {
        mhScreenOcclusion(vUv, depth, uInvViewProj, uAoMode, uCavity, 0, occlusion, bent);
    }
    fragOcc = vec4(occlusion, 0.0, 0.0, 1.0);
    fragBent = vec4(bent, 0.0);
}
