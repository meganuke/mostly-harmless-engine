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
layout(location = 1) out vec3 vNormal;
layout(location = 2) out vec3 vWorldPos;
layout(location = 3) out vec3 vObjectPos;

layout(push_constant) uniform PushConstants
{
    layout(offset = 0) mat4 mvp;
    layout(offset = 64) mat4 model;
} u;

// This pass draws the mesh over the depth its base pass wrote, and tests against it.
// The base pass is invariant (instance.inc.glsl), which also turns off the fused
// multiply-add a compiler may otherwise use. Without the same qualifier here the two
// positions differ in the last bit and the test fails on scattered pixels.
invariant gl_Position;

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vTexCoord = aTexCoord;

    mat3 normalMatrix = transpose(inverse(mat3(u.model)));
    vec3 worldNormal = normalMatrix * normal;
    float normalLen2 = dot(worldNormal, worldNormal);
    vNormal = normalLen2 > 1.0e-8 ? worldNormal * inversesqrt(normalLen2) : vec3(0.0, 1.0, 0.0);
    vWorldPos = (u.model * vec4(position, 1.0)).xyz;
    gl_Position = u.mvp * vec4(position, 1.0);
}
