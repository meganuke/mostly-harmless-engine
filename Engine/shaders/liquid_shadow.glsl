// The shadow a granular LiquidVolume (sand) casts: its heap drawn into one map of the shadow
// atlas, after the meshes that cast there. A triangle over the map's tile; each pixel is a
// ray of the light through the volume's grid (liquid_density.glsl), and where it meets the
// heap its depth is written, as a mesh there would have left it.
//
// The parent declares, before the include:
//   a std140 uniform block with LIQUID_SHADOW_FIELDS, as uSurface
//   float liqCell(int index)      the mass of a cell (the w of the grid's vec4)
// and then includes liquid_density.glsl and liquid_shadow_body.glsl.
// (Two files because the block needs the fields before the functions can be declared.)

#define LIQUID_SHADOW_FIELDS \
    mat4 toWorld; \
    mat4 toDepth; \
    vec4 boxMin; \
    ivec4 grid; \
    vec4 shade; \
    vec4 tile;
// toWorld: the map's clip space into the world, z 0 at its near plane and 1 at its far one.
// toDepth: the world into that clip space: z / w is the depth the map stores.
// boxMin: xyz the lowest corner of the box, w the side of a cell (metres).
// grid: cells along each axis.
// shade: x the mass where the surface is, y how many cells behind the surface the depth is
//   written (so the heap does not shade its own lit side), z 1 or -1 as the picture's y
//   and the clip's go the same way or not, w 1 for a light with no place (the sun): its
//   ray has no start, and what is nearer than the map's near plane still casts.
// tile: xy the corner of the map's tile in pixels, zw 1 / its size.
