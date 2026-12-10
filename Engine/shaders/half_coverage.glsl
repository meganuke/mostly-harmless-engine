// Reverse-Z min/max of the 2x2 full-res depths. R is the farther sample, G the nearer.
// The caller declares sampler2D uMinMax. Discard when this fragment is behind every
// full-res sample. Between them, fade by how close it sits to the near sample.
float halfCoverage()
{
    vec2 mm = texelFetch(uMinMax, ivec2(gl_FragCoord.xy), 0).rg;
    float d = gl_FragCoord.z;
    if (d < mm.x)
    {
        discard;
    }
    float span = mm.y - mm.x;
    if (d >= mm.y || span <= 0.00001)
    {
        return 1.0;
    }
    return clamp((d - mm.x) / span, 0.0, 1.0);
}
