#version 450

layout(std140, set = 0, binding = 0) uniform DecalBlock
{
    mat4 clipFromUnit;
    vec4 invX;
    vec4 invY;
    vec4 invZ;
    vec4 colorOpacity;
} u;

const vec3 kCorner[8] = vec3[](
    vec3(0.0, 0.0, 0.0), vec3(1.0, 0.0, 0.0), vec3(1.0, 1.0, 0.0), vec3(0.0, 1.0, 0.0),
    vec3(0.0, 0.0, 1.0), vec3(1.0, 0.0, 1.0), vec3(1.0, 1.0, 1.0), vec3(0.0, 1.0, 1.0));

const int kIndex[36] = int[](
    0, 1, 2, 0, 2, 3,
    4, 6, 5, 4, 7, 6,
    0, 4, 5, 0, 5, 1,
    1, 5, 6, 1, 6, 2,
    3, 2, 6, 3, 6, 7,
    0, 3, 7, 0, 7, 4);

void main()
{
    vec3 local = kCorner[kIndex[gl_VertexIndex]] - vec3(0.5);
    gl_Position = u.clipFromUnit * vec4(local, 1.0);
}
