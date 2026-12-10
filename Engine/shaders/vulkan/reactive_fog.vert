#version 450

// Reactive fog (Vulkan): one flat grid over the unit square, drawn once per layer (instancing).
// Each layer is lifted onto the ground under the fog (the field's G channel) and stacked
// through the fog height, like shell fur.

layout(location = 0) in vec2 aGrid;

layout(set = 1, binding = 0) uniform sampler2D uField;

layout(push_constant) uniform FogPush
{
    mat4 model;
    mat4 viewProj;
    vec4 extents; // xyz half extents, w fog height
    vec4 noise;   // layer pass: xy inverse target size
    vec4 field;   // xy field texel, z layer alpha, w 1 = draw top layer first
    vec4 color;   // rgb fog color, w layer count
} uFog;

layout(location = 0) out vec3 vWorld;
layout(location = 1) out vec2 vField;
layout(location = 2) out float vLayer;

void main()
{
    int layerCount = int(uFog.color.w);
    int layer = uFog.field.w > 0.5 ? layerCount - 1 - gl_InstanceIndex : gl_InstanceIndex;
    float t = (float(layer) + 0.5) / float(layerCount);
    float ground = textureLod(uField, aGrid, 0.0).g;
    float floorY = -uFog.extents.y + ground * 2.0 * uFog.extents.y;
    vec3 local = vec3(
        (aGrid.x * 2.0 - 1.0) * uFog.extents.x,
        floorY + t * uFog.extents.w,
        (aGrid.y * 2.0 - 1.0) * uFog.extents.z);
    vec4 world = uFog.model * vec4(local, 1.0);
    vWorld = world.xyz;
    vField = aGrid;
    vLayer = t;
    gl_Position = uFog.viewProj * world;
}
