// How much liquid is at a point of a LiquidVolume's grid, for what draws it
// (liquid_surface_body.glsl) and for what casts its shadow (liquid_shadow.glsl).
//
// The parent declares first a block named uSurface with an ivec4 grid (xyz the cells along
// each axis) and float liqCell(int index), the mass of a cell.

float liqMass(ivec3 cell)
{
    ivec3 size = uSurface.grid.xyz;
    if (any(lessThan(cell, ivec3(0))) || any(greaterThanEqual(cell, size)))
    {
        return 0.0;
    }
    return liqCell((cell.z * size.y + cell.y) * size.x + cell.x);
}

// How much liquid is at a point, in cells: the eight cells round it, blended.
float liqDensity(vec3 point)
{
    vec3 q = point - 0.5;
    vec3 low = floor(q);
    vec3 f = q - low;
    ivec3 b = ivec3(low);
    float x00 = mix(liqMass(b), liqMass(b + ivec3(1, 0, 0)), f.x);
    float x10 = mix(liqMass(b + ivec3(0, 1, 0)), liqMass(b + ivec3(1, 1, 0)), f.x);
    float x01 = mix(liqMass(b + ivec3(0, 0, 1)), liqMass(b + ivec3(1, 0, 1)), f.x);
    float x11 = mix(liqMass(b + ivec3(0, 1, 1)), liqMass(b + ivec3(1, 1, 1)), f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}
