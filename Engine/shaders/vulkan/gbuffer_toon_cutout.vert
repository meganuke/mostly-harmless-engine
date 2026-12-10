#version 450
#extension GL_GOOGLE_include_directive : require
#include "instance.inc.glsl"
#define MH_SKIN_SET 2
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"
#include "face_shade.glsl"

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
// The face shade's shape here, a world normal (face_shade.glsl). Zero when the
// material has none.
layout(location = 6) out vec3 vFaceNormal;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    // The bytes of terrain0 and terrain1, which a Toon shader does not use: the face
    // shade's block (FaceShade.h).
    vec4 faceShade0;
    vec4 faceShade1;
} u;

void main()
{
    vTexCoord = aTexCoord;
    vTint = aColor.rgb;
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    vec3 faceShape = vec3(0.0);
    if (u.faceShade0.w > 0.0)
    {
        faceShape = mhSkinDirection(mhFaceShapeNormal(aPosition, u.faceShade0, u.faceShade1));
    }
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
    vFaceNormal = normalMatrix * faceShape;

    gl_Position = mhInstanceMvp(u.mvp) * vec4(position, 1.0);
}
