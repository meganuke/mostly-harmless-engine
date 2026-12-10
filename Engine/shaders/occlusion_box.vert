#version 330 core

uniform mat4 uViewProj;
uniform vec3 uMin;
uniform vec3 uMax;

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
    vec3 local = kCorner[kIndex[gl_VertexID]];
    vec3 world = mix(uMin, uMax, local);
    gl_Position = uViewProj * vec4(world, 1.0);
}
