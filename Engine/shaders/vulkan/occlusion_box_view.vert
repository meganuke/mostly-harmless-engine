#version 450
// WebGPU's occlusion box (issueOcclusionQueries), as occlusion_box.vert: the 36 corners of one
// mesh's world box, which the geometry pass tests against the scene's depth inside a query.
// The box is the instance's (two vec4 each, min and max), so one draw a query needs no
// buffer of its own; the matrix is the G-buffer's (screenClip), so the box lands on the pixels
// its mesh would.

layout(std140, set = 0, binding = 0) uniform OcclusionView
{
    mat4 viewProj;
} u;

layout(std430, set = 0, binding = 1) readonly buffer OcclusionBoxes
{
    vec4 corners[];
} boxes;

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
    vec3 lo = boxes.corners[gl_InstanceIndex * 2].xyz;
    vec3 hi = boxes.corners[gl_InstanceIndex * 2 + 1].xyz;
    gl_Position = u.viewProj * vec4(mix(lo, hi, local), 1.0);
}
