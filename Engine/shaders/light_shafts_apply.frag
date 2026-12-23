#version 400 core

// The scene's light shafts onto the lit picture (LightShafts.h): the half-size march
// (light_shafts.frag) brought up to this pixel without crossing an edge, added (ONE, ONE).

in vec2 vUv;

uniform sampler2D uDepth;
uniform sampler2D uShafts;
uniform mat4 uInvViewProj;
uniform vec3 uCamera;
uniform vec4 uFog[19];
#define MH_FOG(i) uFog[i]

out vec4 fragColor;

#include "world_from_depth.glsl"
#include "fog.glsl"
#define MH_SHAFTS_TEXTURE uShafts
#include "light_shafts_upsample.glsl"

void main()
{
    float depth = textureLod(uDepth, vUv, 0.0).r;
    float dist = kShaftOpenRay;
    bool background = depth <= 0.0001;
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthGl(vUv, 0.25, uInvViewProj) - mhWorldFromDepthGl(vUv, 0.75, uInvViewProj);
        float len = length(ray);
        worldPos = uCamera + (len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0));
    }
    else
    {
        worldPos = mhWorldFromDepthGl(vUv, depth, uInvViewProj);
        dist = min(length(worldPos - uCamera), kShaftOpenRay);
    }
    fragColor = vec4(mhShaftsOverFog(mhShaftsUpsample(vUv, dist), worldPos, background), 0.0);
}
