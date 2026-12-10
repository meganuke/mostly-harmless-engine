#version 450
#extension GL_GOOGLE_include_directive : require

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

#include "transparent_block.glsl"

// One vertex stage for the mesh effect passes (fresnel, highlight, ghost, dissolve edge).
// It draws the bind mesh: a skinned mesh does not get these passes.
void main()
{
    vObjectPos = aPosition;
    vTexCoord = aTexCoord;
    mat3 normalMatrix = transpose(inverse(mat3(u.model)));
    vec3 worldNormal = normalMatrix * aNormal;
    float normalLen2 = dot(worldNormal, worldNormal);
    vNormal = normalLen2 > 1.0e-8 ? worldNormal * inversesqrt(normalLen2) : vec3(0.0, 1.0, 0.0);
    vWorldPos = (u.model * vec4(aPosition, 1.0)).xyz;
    gl_Position = u.mvp * vec4(aPosition, 1.0);
}
