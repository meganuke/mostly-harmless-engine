#version 450
#extension GL_GOOGLE_include_directive : require

// The scene's light shafts, the march (LightShafts.h, light_shafts.glsl): at half size, the
// light the air scatters along each pixel's ray, and in alpha the ray's length, for the
// upsample (light_shafts_apply.frag). The frame block has the lights, the shadow maps and
// the fog.

#include "world_from_depth.glsl"
#define MH_FOG_NO_PICTURE
#include "fog_frame_vulkan.glsl"
#define MH_SHADOW_MATRIX(i) uFrame.shadowMatrix[i]
#define MH_SHADOW_TILE(i) uFrame.shadowTile[i]
#define MH_SHADOW_PHASE uFrame.shadowParams.x

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
// The fog's own picture (light_shafts.glsl, mhLightShafts).
layout(location = 1) out vec4 fragFog;

layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 3) uniform sampler2DShadow uShadowAtlas;

layout(push_constant) uniform ShaftPush
{
    vec4 v[8];
} uShafts;
#define MH_SHAFTS(i) uShafts.v[i]
#define MH_SHAFT_VULKAN_DEPTH true
#define MH_SHAFT_LIGHT_POS_TYPE(i) uFrame.lightPosType[i]
#define MH_SHAFT_LIGHT_COLOR(i) uFrame.lightColorIntensity[i]
#define MH_SHAFT_LIGHT_DIR_RANGE(i) uFrame.lightDirRange[i]
#define MH_SHAFT_LIGHT_SPOT(i) uFrame.lightSpot[i]
#define MH_SHAFT_LIGHT_SHADOW(i) uFrame.lightShadow[i]

#include "light_vector.glsl"
#include "directional_cascade.glsl"
#include "cube_shadow.glsl"
#include "fog.glsl"
#include "light_shafts_upsample.glsl"
#include "light_shafts.glsl"

void main()
{
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, uv, 0.0).r;
    vec3 camera = MH_SHAFTS(3).xyz;
    vec3 dir;
    float rayLength;
    // Cleared reverse-Z depth: nothing was drawn here, the ray leaves the scene.
    if (depth <= 0.0001)
    {
        vec3 ray = mhWorldFromDepthVk(uv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(uv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        dir = len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0);
        rayLength = kShaftOpenRay;
    }
    else
    {
        vec3 ray = mhWorldFromDepthVk(uv, depth, uFrame.invViewProj) - camera;
        rayLength = length(ray);
        dir = rayLength > 0.000001 ? ray / rayLength : vec3(0.0, 0.0, -1.0);
    }
    vec3 light;
    vec4 fogPicture;
    mhLightShafts(dir, rayLength, gl_FragCoord.xy, light, fogPicture);
    fragColor = vec4(light, min(rayLength, kShaftOpenRay));
    fragFog = fogPicture;
}
