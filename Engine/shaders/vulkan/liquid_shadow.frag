#version 450
#extension GL_GOOGLE_include_directive : require

// The shadow of a granular LiquidVolume, into one map of the shadow atlas (liquid_shadow.glsl).
// A triangle over the map's tile; the pixels the heap does not cover keep what they hold.
// Vulkan's shadow pass draws it, and WebGPU's from the same file.

#include "liquid_shadow.glsl"

layout(std140, set = 0, binding = 0) uniform LiquidShadow
{
    LIQUID_SHADOW_FIELDS
} uSurface;

// xyz: the velocity of the cell. w: its mass.
layout(std430, set = 0, binding = 1) readonly buffer LiquidGrid
{
    vec4 cells[];
} uGrid;

float liqCell(int index)
{
    return uGrid.cells[index].w;
}

#include "liquid_density.glsl"
#include "liquid_shadow_body.glsl"

void main()
{
    float depth;
    if (!liquidShadowDepth(gl_FragCoord.xy, depth))
    {
        discard;
    }
    gl_FragDepth = depth;
}
