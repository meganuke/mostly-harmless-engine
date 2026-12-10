// Two-position Bayer. fade <= 0 keeps every pixel. invert > 0.5 is the coarse draw.
// The two draws use the same fade and opposite invert, so every pixel is kept once.
void lodDither(float fade, float invert)
{
    if (fade <= 0.0)
    {
        return;
    }
    float bayer = ((int(gl_FragCoord.x) ^ int(gl_FragCoord.y)) & 1) == 0 ? 0.25 : 0.75;
    if (invert > 0.5)
    {
        if (fade <= bayer)
        {
            discard;
        }
    }
    else if (fade > bayer)
    {
        discard;
    }
}
