// The camera's vignette: the picture darkens toward its corners. strength, 0 to 1, is
// the share of the light lost in the corner itself. Nothing is lost within 40 % of the
// way from the centre to a corner. The tonemap pass multiplies the lit picture by this
// before its curve, so a bright corner rolls off as any highlight does.
float mhVignette(vec2 uv, float strength)
{
    vec2 fromCentre = uv * 2.0 - 1.0;
    // 1 in a corner.
    float away = length(fromCentre) * 0.70710678;
    return 1.0 - clamp(strength, 0.0, 1.0) * smoothstep(0.4, 1.0, away);
}
