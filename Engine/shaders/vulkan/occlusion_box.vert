#version 450

layout(push_constant) uniform PushConstants
{
    mat4 viewProj;
    vec4 boxMin;
    vec4 boxMax;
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
    vec3 local = kCorner[kIndex[gl_VertexIndex]];
    vec3 world = mix(u.boxMin.xyz, u.boxMax.xyz, local);
    gl_Position = u.viewProj * vec4(world, 1.0);
}
