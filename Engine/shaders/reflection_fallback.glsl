// First reflection layer. A fixed world-space sky and ground, added once on
// the Disney ambient draw. No screen trace and no noise. Roughness 1 keeps
// the weight at zero.

// skyVisibility is how much of the sky the surface sees (sky_visibility.glsl). It only
// scales the scene sky: under cover that reflection goes, and a screen-space hit is all
// that is left. The fixed gradient of a scene without a sky ignores it.
vec3 reflectionFallback(vec3 N, vec3 V, vec3 baseColor, float metallic, float roughness, float skyVisibility)
{
#ifdef MH_SKY
    // A scene sky replaces the fixed gradient below: the sky along the reflected ray,
    // blurred by roughness, times the environment BRDF. The parent includes sky.glsl first.
    if (mhSkyOn())
    {
        vec3 skyF0 = mix(vec3(0.04), baseColor, clamp(metallic, 0.0, 1.0));
        float skyFacing = clamp(dot(N, V), 0.0, 1.0);
        return mhSkySpecular(reflect(-V, N), roughness) * mhSkyEnvBrdf(skyF0, roughness, skyFacing) * skyVisibility;
    }
#endif
    float gloss = 1.0 - clamp(roughness, 0.0, 1.0);
    vec3 R = reflect(-V, N);
    float sky = clamp(R.y * 0.5 + 0.5, 0.0, 1.0);
    vec3 env = mix(vec3(0.06, 0.045, 0.03), vec3(0.32, 0.48, 0.82), sky);
    vec3 f0 = mix(vec3(0.04), baseColor, clamp(metallic, 0.0, 1.0));
    float facing = clamp(dot(N, V), 0.0, 1.0);
    float fresnel = pow(1.0 - facing, 5.0);
    vec3 F = f0 + (1.0 - f0) * fresnel;
    return env * F * gloss;
}

vec3 reflectionFallback(vec3 N, vec3 V, vec3 baseColor, float metallic, float roughness)
{
    return reflectionFallback(N, V, baseColor, metallic, roughness, 1.0);
}
