// What the programs of a LiquidSurface share (LiquidSurface.h): a sheet of water as a
// field of heights over its level, on which waves travel.

layout(set = 0, binding = 0) uniform SurfaceParams
{
    // x, y: cells across (world X) and along (world Z). z: the side of a block of the
    // report, in cells. w: how many shapes.
    ivec4 grid;
    // x, z: the lowest corner of the rectangle, in the world. y: the level. w: the side of
    // a cell, in metres.
    vec4 origin;
    // x: the time of a step, seconds. y: how fast a wave travels, metres a second. z: how
    // fast the waves die, per second. w: how far from the level they may reach, metres.
    vec4 wave;
    // x: how hard what moves through the water pushes it.
    vec4 push;
} uSurfaceSim;

// A cell: x how fast its height changes, y the mean of its height over the last half second,
// w its height over the level (the surface pass reads the w of a grid).
// Something in the water.
struct SurfaceShape
{
    vec4 a;        // xyz: the lower end of its upright capsule, in the world. w: radius
    vec4 b;        // xyz: the upper end. w: 0 a body, 1 a splash (once, at a, of radius a.w)
    vec4 velocity; // xyz: how it moves, metres a second. w: a splash's strength, metres a second
};

int surfaceIndex(ivec2 cell)
{
    return cell.y * uSurfaceSim.grid.x + cell.x;
}
