#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
// The vertex colour: rgb tints the albedo. White on a mesh that has none.
layout(location = 5) in vec4 aColor;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"
#include "face_shade.glsl"

uniform mat4 uMVP;
// The same position, to the last bit, in every program that draws this mesh: the base pass,
// the motion vectors and the outline mask test their depth for equality against another's.
invariant gl_Position;
uniform mat4 uModel;

out vec2 vTexCoord;
out vec3 vT;
out vec3 vB;
out vec3 vN;
out vec3 vObjectPos;
out vec3 vTint;
// The face shade's shape here, a world normal (face_shade.glsl). Zero when the
// material has none.
out vec3 vFaceNormal;
// The face shade's block (FaceShade.h).
uniform vec4 uFaceShade[2];

void main()
{
    vTexCoord = aTexCoord;
    vTint = aColor.rgb;
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    vec3 faceShape = vec3(0.0);
    if (uFaceShade[0].w > 0.0)
    {
        faceShape = mhSkinDirection(mhFaceShapeNormal(aPosition, uFaceShade[0], uFaceShade[1]));
    }
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;

    mat3 normalMatrix = transpose(inverse(mat3(uModel)));
    vec3 N = normalize(normalMatrix * normal);
    vec3 T = normalize(mat3(uModel) * tangent);
    T = normalize(T - N * dot(N, T));
    vec3 B = cross(N, T) * aBitangentSign;

    vT = T;
    vB = B;
    vN = N;
    vFaceNormal = normalMatrix * faceShape;

    gl_Position = uMVP * vec4(position, 1.0);
}
