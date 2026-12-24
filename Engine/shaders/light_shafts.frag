#version 400 core

// The scene's light shafts, the march (LightShafts.h, light_shafts.glsl): at half size, the
// light the air scatters along each pixel's ray, and in alpha the ray's length, for the
// upsample (light_shafts_apply.frag).

in vec2 vUv;

uniform sampler2D uDepth;
uniform mat4 uInvViewProj;
uniform vec4 uFog[19];
#define MH_FOG(i) uFog[i]
uniform vec4 uShafts[8];
#define MH_SHAFTS(i) uShafts[i]
#define MH_SHAFT_VULKAN_DEPTH false
#define MH_SHAFT_LIGHT_POS_TYPE(i) uLightPosType[i]
#define MH_SHAFT_LIGHT_COLOR(i) uLightColorIntensity[i]
#define MH_SHAFT_LIGHT_DIR_RANGE(i) uLightDirRange[i]
#define MH_SHAFT_LIGHT_SPOT(i) uLightSpot[i]
#define MH_SHAFT_LIGHT_SHADOW(i) uLightShadow[i]

layout(location = 0) out vec4 fragColor;
// The fog's own picture (light_shafts.glsl, mhLightShafts).
layout(location = 1) out vec4 fragFog;

#include "world_from_depth.glsl"
#include "light_block.glsl"
#include "light_vector.glsl"
#include "shadow_atlas_gl.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"
#include "fog.glsl"
#include "light_shafts_upsample.glsl"
#include "light_shafts.glsl"

void main()
{
    float depth = textureLod(uDepth, vUv, 0.0).r;
    vec3 camera = MH_SHAFTS(3).xyz;
    vec3 dir;
    float rayLength;
    // Cleared reverse-Z depth: nothing was drawn here, the ray leaves the scene.
    if (depth <= 0.0001)
    {
        vec3 ray = mhWorldFromDepthGl(vUv, 0.25, uInvViewProj) - mhWorldFromDepthGl(vUv, 0.75, uInvViewProj);
        float len = length(ray);
        dir = len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0);
        rayLength = kShaftOpenRay;
    }
    else
    {
        vec3 ray = mhWorldFromDepthGl(vUv, depth, uInvViewProj) - camera;
        rayLength = length(ray);
        dir = rayLength > 0.000001 ? ray / rayLength : vec3(0.0, 0.0, -1.0);
    }
    vec3 light;
    vec4 fogPicture;
    mhLightShafts(dir, rayLength, gl_FragCoord.xy, light, fogPicture);
    fragColor = vec4(light, min(rayLength, kShaftOpenRay));
    fragFog = fogPicture;
}
