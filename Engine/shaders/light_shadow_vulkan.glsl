// Vulkan lighting shadow. The parent declares uFrame, the shadow atlas sampler and
// MH_SHADOW_MATRIX / MH_SHADOW_TILE, and includes directional_cascade.glsl and
// cube_shadow.glsl first. uFrame.lightShadow[i].w is the light's shadow slot, or -1:
// its maps are slot * 6 + face. The screen mask is sampled with v flipped.
// Cascade depth is Vulkan.

float lightShadow(int i, vec3 worldPos, vec3 N, vec3 L)
{
    if (i >= MAX_SHADOW_LIGHTS)
    {
        return 1.0;
    }
    if (uFrame.lightSpot[i].z < 0.5)
    {
        return 1.0;
    }
    float strength = clamp(uFrame.lightShadow[i].y, 0.0, 1.0);
    if (strength <= 0.0)
    {
        return 1.0;
    }
    int slot = int(uFrame.lightShadow[i].w);
    if (slot < 0)
    {
        return 1.0;
    }
    int type = int(uFrame.lightPosType[i].w);
    float lit = 1.0;
    if (type == 1)
    {
        if (i == int(uFrame.lightCount.z))
        {
            // Same orientation as the G-buffer: the top of the view is texture v = 0.
            lit = texture(uShadowMask, vec2(vUv.x, 1.0 - vUv.y)).r;
        }
        else
        {
            lit = directionalCascadeShadow(
                slot * 6, uFrame.lightShadow[i].x, uFrame.lightShadow[i].z, worldPos, N, L, true);
        }
    }
    else if (type == 0)
    {
        lit = mhCubeShadow(
            worldPos,
            N,
            L,
            uFrame.lightPosType[i].xyz,
            uFrame.lightDirRange[i].w,
            uFrame.lightShadow[i].x,
            uFrame.lightShadow[i].z,
            slot * 6);
    }
    else
    {
        lit = spotProjectiveShadow(
            MH_SHADOW_MATRIX(slot * 6),
            MH_SHADOW_TILE(slot * 6),
            uFrame.lightShadow[i].x,
            uFrame.lightShadow[i].z,
            worldPos,
            N,
            L,
            true);
    }
    return mix(1.0, lit, strength);
}
