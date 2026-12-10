#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 2
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec3 vObjectPos;
layout(location = 3) out vec3 vFogPos;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
} u;

// This pass draws the mesh over the depth its base pass wrote, and tests against it.
// The base pass is invariant (instance.inc.glsl), which also turns off the fused
// multiply-add a compiler may otherwise use. Without the same qualifier here the two
// positions differ in the last bit and the test fails on scattered pixels.
invariant gl_Position;

void main()
{
    vec3 position = aPosition;
    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vTexCoord = aTexCoord;
    vColor = aColor * u.color;
    vFogPos = (u.model * vec4(position, 1.0)).xyz;
    gl_Position = u.mvp * vec4(position, 1.0);
}
