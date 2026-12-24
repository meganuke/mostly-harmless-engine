#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's light shafts, the march (lightShaftsPass), as light_shafts.frag: at half size, the
// light the air scatters along each pixel's ray, and in alpha the ray's length. It writes its
// rows top first, as the G-buffer runs, and reads the G-buffer at its own uv, as the indirect
// trace does. The scene frame (separate) has the lights, the shadow maps, their atlas and
// the fog.
#include "world_from_depth.glsl"
#define MH_SCENE_FRAME_SEPARATE
#include "scene_light_frame.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;
// The fog's own picture (light_shafts.glsl, mhLightShafts).
layout(location = 1) out vec4 fragFog;

// The shafts block (LightShafts.h).
layout(std140, set = 0, binding = 4) uniform ShaftBlock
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
#include "light_shafts_upsample.glsl"
#include "light_shafts.glsl"

void main()
{
    float depth = textureLod(MH_SCENE_DEPTH, vUv, 0.0).r;
    vec3 camera = MH_SHAFTS(3).xyz;
    vec3 dir;
    float rayLength;
    // Cleared reverse-Z depth: nothing was drawn here, the ray leaves the scene.
    if (depth <= 0.0001)
    {
        vec3 ray = mhWorldFromDepthVk(vUv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(vUv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        dir = len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0);
        rayLength = kShaftOpenRay;
    }
    else
    {
        vec3 ray = mhWorldFromDepthVk(vUv, depth, uFrame.invViewProj) - camera;
        rayLength = length(ray);
        dir = rayLength > 0.000001 ? ray / rayLength : vec3(0.0, 0.0, -1.0);
    }
    vec3 light;
    vec4 fogPicture;
    mhLightShafts(dir, rayLength, gl_FragCoord.xy, light, fogPicture);
    fragColor = vec4(light, min(rayLength, kShaftOpenRay));
    fragFog = fogPicture;
}
