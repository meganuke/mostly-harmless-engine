#version 400 core

// The scene's light shafts onto the lit picture (LightShafts.h): the half-size march
// (light_shafts.frag) brought up to this pixel without crossing an edge, added (ONE, ONE).

in vec2 vUv;

uniform sampler2D uDepth;
uniform sampler2D uShafts;
uniform mat4 uInvViewProj;
uniform vec3 uCamera;

out vec4 fragColor;

#include "world_from_depth.glsl"
#define MH_SHAFTS_TEXTURE uShafts
#include "light_shafts_upsample.glsl"

void main()
{
    float depth = textureLod(uDepth, vUv, 0.0).r;
    float dist = kShaftOpenRay;
    if (depth > 0.0001)
    {
        dist = min(length(mhWorldFromDepthGl(vUv, depth, uInvViewProj) - uCamera), kShaftOpenRay);
    }
    fragColor = vec4(mhShaftsUpsample(vUv, dist), 0.0);
}
