// First indirect layer. `shadow` is the lit amount this light already sampled
// for the direct term. A lit pixel stays on that BRDF. A blocked pixel gets a
// stable diffuse fill of the same light color. No noise and no second shadow
// pass. The probe grid supplies a baked color.

const float kShadowBounce = 0.08;

vec3 shadowMapBounce(vec3 baseColor, float metallic, vec3 N, vec3 light, float shadow)
{
    float blocked = clamp(1.0 - shadow, 0.0, 1.0);
    float sky = clamp(N.y * 0.5 + 0.5, 0.0, 1.0);
    return baseColor * (1.0 - clamp(metallic, 0.0, 1.0)) * light * blocked * sky * kShadowBounce;
}
