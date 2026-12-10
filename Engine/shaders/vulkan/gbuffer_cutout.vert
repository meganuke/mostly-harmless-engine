#version 450
#extension GL_GOOGLE_include_directive : require
#include "instance.inc.glsl"
#define MH_SKIN_SET 2
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
// The vertex colour: rgb tints the albedo. White on a mesh that has none.
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec3 vT;
layout(location = 2) out vec3 vB;
layout(location = 3) out vec3 vN;
layout(location = 4) out vec3 vObjectPos;
layout(location = 5) out vec3 vTint;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
} u;

void main()
{
    vTint = aColor.rgb;
    vTexCoord = aTexCoord;
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;

    mat3 normalMatrix = transpose(inverse(mat3(mhInstanceModel(u.model))));
    vec3 N = normalize(normalMatrix * normal);
    vec3 T = normalize(mat3(mhInstanceModel(u.model)) * tangent);
    T = normalize(T - N * dot(N, T));
    vec3 B = cross(N, T) * aBitangentSign;

    vT = T;
    vB = B;
    vN = N;

    gl_Position = mhInstanceMvp(u.mvp) * vec4(position, 1.0);
}
