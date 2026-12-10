#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
} u;

layout(location = 0) out vec3 vObjectPos;

// This pass draws the mesh over the depth its base pass wrote, and tests against it.
// The base pass is invariant (instance.inc.glsl), which also turns off the fused
// multiply-add a compiler may otherwise use. Without the same qualifier here the two
// positions differ in the last bit and the test fails on scattered pixels.
invariant gl_Position;

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    // Same gl_Position as the depth pre-pass. Terrain binds the empty palette.
    // aTexCoord and aBitangentSign stay declared so the vertex layout matches.
    gl_Position = u.mvp * vec4(position, 1.0);
}
