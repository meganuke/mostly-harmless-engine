#version 450
#extension GL_GOOGLE_include_directive : require
#include "face_shade.glsl"

// gbuffer_cube.vert for the meshes the renderer draws together (WebGPU's batches): draws
// that differ only in where they stand are one instanced draw. The world matrix and the
// clip matrix come with the instance (InstanceMatrices). The clip matrix is the one the
// CPU computes for a single draw, not a product made here: the passes that draw a mesh
// again over this depth send that same matrix, and a product made on the GPU differs from
// it in the last bits. The block's mvp and model are not read. Everything else is the
// same as gbuffer_cube.vert, and so is the fragment shader.

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec3 inNormal;
layout(location = 2) in vec3 inColor;
layout(location = 3) in vec2 inTexCoord;
layout(location = 4) in vec3 inTangent;
layout(location = 5) in float inBitangentSign;
// InstanceMatrices::world, a column an attribute.
layout(location = 6) in vec4 inWorld0;
layout(location = 7) in vec4 inWorld1;
layout(location = 8) in vec4 inWorld2;
layout(location = 9) in vec4 inWorld3;
// InstanceMatrices::clip.
layout(location = 10) in vec4 inClip0;
layout(location = 11) in vec4 inClip1;
layout(location = 12) in vec4 inClip2;
layout(location = 13) in vec4 inClip3;

layout(location = 0) out vec3 vNormal;
layout(location = 1) out vec3 vColor;
layout(location = 2) out vec2 vTexCoord;
layout(location = 3) out vec3 vTangent;
layout(location = 4) out vec3 vBitangent;
layout(location = 5) out vec3 vObjectPos;
layout(location = 6) out vec3 vFaceNormal;

layout(set = 0, binding = 0) uniform Transform
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 surface0;
    vec4 surface1;
    vec4 surface2;
    vec4 surface3;
    vec4 surface4;
} u;

void main()
{
    mat4 world = mat4(inWorld0, inWorld1, inWorld2, inWorld3);
    mat3 normalMatrix = transpose(inverse(mat3(world)));
    vec3 N = normalMatrix * inNormal;
    vec3 T = mat3(world) * inTangent;
    float nn = dot(N, N);
    if (nn > 0.0)
    {
        T -= N * (dot(N, T) / nn);
    }
    vNormal = N;
    vFaceNormal = u.surface3.w > 0.0 ? normalMatrix * mhFaceShapeNormal(inPosition, u.surface3, u.surface4) : vec3(0.0);
    vTangent = T;
    vBitangent = cross(N, T) * inBitangentSign;
    vColor = inColor * u.color.rgb;
    vTexCoord = inTexCoord;
    vObjectPos = inPosition;
    gl_Position = mat4(inClip0, inClip1, inClip2, inClip3) * vec4(inPosition, 1.0);
}
