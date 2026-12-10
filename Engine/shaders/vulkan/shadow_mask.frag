#version 450
#extension GL_GOOGLE_include_directive : require
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

const int MAX_LIGHTS = 512;
const int MAX_SHADOW_LIGHTS = 16;

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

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
    // The scene sky. Declared only so the tiles after it land where the buffer has them.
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

layout(set = 1, binding = 1) uniform sampler2D uNormal;
layout(set = 1, binding = 2) uniform sampler2D uDepth;
layout(set = 1, binding = 3) uniform sampler2DShadow uShadowAtlas;
// The atlas as plain depth: this pass searches it for the sun's occluders.
#define MH_SHADOW_PCSS
layout(set = 1, binding = 10) uniform sampler2D uShadowAtlasDepth;
// The sun's angular size: the tangent of its radius (LightData::angularDiameterDegrees).
#define MH_SHADOW_SUN_SPREAD uFrame.lightSpot[int(uFrame.lightCount.z)].w

#include "directional_cascade.glsl"

void main()
{
    int index = int(uFrame.lightCount.z);
    if (index < 0)
    {
        fragColor = vec4(1.0, 0.0, 0.0, 1.0);
        return;
    }
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = texture(uDepth, gUv).r;
    if (isSkyDepth(depth))
    {
        fragColor = vec4(1.0, 0.0, 0.0, 1.0);
        return;
    }

    vec3 N = unpackNormal(texture(uNormal, gUv));
    vec3 worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    vec3 L = normalize(-uFrame.lightDirRange[index].xyz);
    int slot = int(uFrame.lightShadow[index].w);
    float lit = 1.0;
    if (slot >= 0)
    {
        lit = directionalCascadeShadow(
            slot * 6, uFrame.lightShadow[index].x, uFrame.lightShadow[index].z, worldPos, N, L, true);
    }
    fragColor = vec4(lit, 0.0, 0.0, 1.0);
}
