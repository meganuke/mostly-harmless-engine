// How much of the sky a surface sees, 0..1 (Sky.h). The scene holds a hidden light that
// points straight down and only casts a shadow: its 256 m shadow map is the scene seen from
// above. A point that map shadows has something over it and does not see the sky. The
// filter is wide, 16 taps over 4.5 texels of 12.5 cm, so the edge of a roof fades over
// about a metre and not along a line.
//
// The parent defines MH_SKY and includes sky.glsl and directional_cascade.glsl first, and
// defines MH_SKY_VULKAN_DEPTH as true or false for the depth range of its shadow matrices.
// Slot 5 to 8 of the sky block are that map's matrix. Slot 3 a is the index of the map
// plus one: its tile in the shadow atlas is MH_SHADOW_TILE of that index.

float mhSkyVisibility(vec3 worldPos, vec3 N)
{
    float slot = MH_SKY(3).a - 1.0;
    if (!mhSkyOn() || slot < 0.0)
    {
        return 1.0;
    }
    mat4 above = mat4(MH_SKY(5), MH_SKY(6), MH_SKY(7), MH_SKY(8));
    float lit = sampleShadowCascadeDisk(above, MH_SHADOW_TILE(int(slot + 0.5)), worldPos, N, vec3(0.0, 1.0, 0.0), 16, 4.5, shadowPixelTurn(), MH_SKY_VULKAN_DEPTH);
    // Outside the map nothing is known to be overhead.
    return lit < 0.0 ? 1.0 : lit;
}
