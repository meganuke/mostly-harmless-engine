#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

const int MAX_LIGHTS = 512;
const int MAX_SHADOW_LIGHTS = 16;

layout(set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
    vec4 lightPosType[MAX_LIGHTS];
    vec4 lightColorIntensity[MAX_LIGHTS];
    vec4 lightDirRange[MAX_LIGHTS];
    vec4 lightSpot[MAX_LIGHTS];
    vec4 lightShadow[MAX_LIGHTS];
    mat4 shadowMatrix[MAX_SHADOW_LIGHTS * 6];
    // The scene sky (Sky.h, sky.glsl). The fields above only place it.
    vec4 sky[20];
    // The tile of each shadow map in the atlas (Render/ShadowAtlas.h): xy corner, zw size,
    // in atlas uv. zw 0: no map. Indexed like shadowMatrix.
    vec4 shadowTile[MAX_SHADOW_LIGHTS * 6];
    // x: the number of the frame that turns the shadow filter under TAA, 0 without it.
    vec4 shadowParams;
} uFrame;
#define MH_SHADOW_MATRIX(i) uFrame.shadowMatrix[i]
#define MH_SHADOW_TILE(i) uFrame.shadowTile[i]
#define MH_SHADOW_PHASE uFrame.shadowParams.x
#define MH_SKY(i) uFrame.sky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
layout(set = 1, binding = 11) uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
// The shadow array of the lighting set, for the sky occluder (sky_visibility.glsl).
layout(set = 1, binding = 3) uniform sampler2DShadow uShadowAtlas;
layout(set = 2, binding = 0) uniform sampler2D uLit;

layout(push_constant) uniform ViewProjBlock
{
    mat4 viewProj;
} uPush;

#include "normal_pack.glsl"
#include "sky.glsl"
#include "directional_cascade.glsl"
#define MH_SKY_VULKAN_DEPTH true
#include "sky_visibility.glsl"
#include "reflection_fallback.glsl"
#include "reflection_trace.glsl"

void main()
{
    // Same flip as lighting_disney. The pass uses the negative viewport.
    vec2 uv = vec2(vUv.x, 1.0 - vUv.y);
    fragColor = vec4(screenReflection(uv, uFrame.invViewProj, uPush.viewProj, uFrame.viewPos.xyz, 1), 0.0);
}
