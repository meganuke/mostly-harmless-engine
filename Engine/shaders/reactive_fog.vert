#version 400 core

// Reactive fog: one flat grid over the unit square, drawn once per layer (instancing). Each
// layer is lifted onto the ground under the fog (the field's G channel) and stacked
// uLayerCount times through the fog height, like shell fur.

layout(location = 0) in vec2 aGrid;

uniform mat4 uModel;
uniform mat4 uViewProj;
uniform vec3 uExtents;
uniform float uFogHeight;
uniform int uLayerCount;
uniform int uReverse;
uniform sampler2D uField;

out vec3 vWorld;
out vec2 vField;
out float vLayer;

void main()
{
    int layer = uReverse != 0 ? uLayerCount - 1 - gl_InstanceID : gl_InstanceID;
    float t = (float(layer) + 0.5) / float(uLayerCount);
    float ground = textureLod(uField, aGrid, 0.0).g;
    float floorY = -uExtents.y + ground * 2.0 * uExtents.y;
    vec3 local = vec3(
        (aGrid.x * 2.0 - 1.0) * uExtents.x,
        floorY + t * uFogHeight,
        (aGrid.y * 2.0 - 1.0) * uExtents.z);
    vec4 world = uModel * vec4(local, 1.0);
    vWorld = world.xyz;
    vField = aGrid;
    vLayer = t;

    gl_Position = uViewProj * world;
}
