// OpenGL lighting shadow. The parent declares the light uniforms and includes
// shadow_atlas_gl.glsl, directional_cascade.glsl and cube_shadow.glsl first.
// uLightShadow[i].w is the light's shadow slot, or -1: its maps are slot * 6 + face.

// 1 for the soft filter. A shader that wants one tap defines this as 0.0 before the include.
#ifndef MH_SHADOW_SOFT
#define MH_SHADOW_SOFT(index) uLightShadow[index].x
#endif

float lightShadow(int i, vec3 worldPos, vec3 N, vec3 L)
{
    if (i >= MAX_SHADOW_LIGHTS)
    {
        return 1.0;
    }
    if (uLightSpot[i].z < 0.5)
    {
        return 1.0;
    }
    float strength = clamp(uLightShadow[i].y, 0.0, 1.0);
    if (strength <= 0.0)
    {
        return 1.0;
    }
    int slot = int(uLightShadow[i].w);
    if (slot < 0)
    {
        return 1.0;
    }
    int type = int(uLightPosType[i].w);
    float lit = 1.0;
    if (type == 1)
    {
        if (i == uShadowMaskIndex)
        {
            lit = texture(uShadowMask, vUv).r;
        }
        else
        {
            lit = directionalCascadeShadow(slot * 6, MH_SHADOW_SOFT(i), uLightShadow[i].z, worldPos, N, L, false);
        }
    }
    else if (type == 0)
    {
        lit = mhCubeShadow(
            worldPos,
            N,
            L,
            uLightPosType[i].xyz,
            uLightDirRange[i].w,
            MH_SHADOW_SOFT(i),
            uLightShadow[i].z,
            slot * 6);
    }
    else
    {
        lit = spotProjectiveShadow(
            MH_SHADOW_MATRIX(slot * 6),
            MH_SHADOW_TILE(slot * 6),
            MH_SHADOW_SOFT(i),
            uLightShadow[i].z,
            worldPos,
            N,
            L,
            false);
    }
    return mix(1.0, lit, strength);
}
