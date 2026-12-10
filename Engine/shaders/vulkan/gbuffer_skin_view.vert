#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 1
#include "skinning.inc.glsl"
#include "face_shade.glsl"

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inTexCoord;
layout(location = 4) in vec3 inTangent;
layout(location = 5) in float inBitangentSign;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vColor;
layout(location = 2) out vec2 vTexCoord;
layout(location = 3) out vec3 vTangent;
layout(location = 4) out vec3 vBitangent;
layout(location = 5) out vec3 vObjectPos;
// The face shade's shape here, a world normal (face_shade.glsl). Zero when the material
// has none.
layout(location = 6) out vec3 vFaceNormal;

layout(set = 0, binding = 0) uniform Transform
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 surface0;
    vec4 surface1;
    vec4 surface2;
    // The face shade's block (FaceShade.h): surface3 the centre and how much, surface4
    // forward and how flat.
    vec4 surface3;
    vec4 surface4;
} u;

// Same outputs as gbuffer_cube.vert. Skin runs in mesh space, then the model matrix.
// The WebGPU compile negates clip Y once. The material maps live on set 1.
void main()
{
    vec3 position = inPosition;
    vec3 normal = inNormal;
    vec3 tangent = inTangent;
    vec3 faceShape = vec3(0.0);
    if (u.surface3.w > 0.0)
    {
        faceShape = mhSkinDirection(mhFaceShapeNormal(inPosition, u.surface3, u.surface4));
    }
    mhApplySkin(position, normal, tangent);
    mat3 normalMatrix = transpose(inverse(mat3(u.model)));
    vec3 N = normalMatrix * normal;
    vec3 T = mat3(u.model) * tangent;
    float nn = dot(N, N);
    if (nn > 0.0)
    {
        T -= N * (dot(N, T) / nn);
    }
    vNormal = N;
    vFaceNormal = normalMatrix * faceShape;
    vTangent = T;
    vBitangent = cross(N, T) * inBitangentSign;
    vColor = inColor * u.color.rgb;
    vTexCoord = inTexCoord;
    vObjectPos = position;
    gl_Position = u.mvp * vec4(position, 1.0);
}
