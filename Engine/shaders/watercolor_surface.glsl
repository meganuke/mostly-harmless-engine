// The surface of the Watercolor comic style (Watercolor.h), for the G-buffer shaders: what
// is done to the colour of a surface before the light, so that it looks painted by hand and
// the marks stay on the surface as the camera moves. The scene picks one of two:
//   0, none:   the texture as the artist painted it.
//   1, wash:   the texture goes through a painter's filter, which turns its fine noise
//              into flat patches with a brushed border. For textures with detail.
// A texture of flat colours, such as a palette, has nothing for the filter to work on: it is
// painted by hand (docs/watercolor-textures.md).
// The parent declares the sampler uAlbedo before it includes this file.

// One number per draw carries the key of the object, 0 to 1, plus 2 for each step of the
// surface (watercolorSurfaceCode in Watercolor.h).
float surfaceMode(float code)
{
    return floor(code * 0.5 + 0.001);
}

float surfaceKey(float code)
{
    return code - 2.0 * surfaceMode(code);
}

// The wash: around the texel, eight overlapping wedges of a round window each give their
// mean, and the ones whose colours agree most count most. Noise goes flat, a border between
// two colours stays sharp and nothing bleeds across it; the window being round, the patches
// meet along brushed curves and not along the squares of the texel grid. The window grows
// with the mip the surface is seen at, so the patches keep their size on screen.
vec3 washedAlbedo(vec2 uv)
{
    vec2 size = vec2(textureSize(uAlbedo, 0));
    vec2 dx = dFdx(uv) * size;
    vec2 dy = dFdy(uv) * size;
    float lod = max(0.5 * log2(max(max(dot(dx, dx), dot(dy, dy)), 0.000001)), 0.0);
    vec2 texel = exp2(lod) * 1.4 / size;
    vec3 centre = textureLod(uAlbedo, uv, lod).rgb;
    vec3 sum[8];
    vec3 sq[8];
    float total[8];
    for (int k = 0; k < 8; ++k)
    {
        sum[k] = centre;
        sq[k] = centre * centre;
        total[k] = 1.0;
    }
    for (int ring = 1; ring <= 3; ++ring)
    {
        for (int j = 0; j < 8; ++j)
        {
            // Each ring is turned half a step from the one before.
            float angle = (float(j) + 0.5 * float(ring)) * 0.7853982;
            vec2 dir = vec2(cos(angle), sin(angle));
            vec3 c = textureLod(uAlbedo, uv + dir * (float(ring) * texel), lod).rgb;
            // The far taps count less.
            float reach = 1.0 - 0.2 * float(ring);
            for (int k = 0; k < 8; ++k)
            {
                float wedge = float(k) * 0.7853982;
                float w = max(dot(dir, vec2(cos(wedge), sin(wedge))), 0.0);
                w = w * w * w * w * reach;
                sum[k] += c * w;
                sq[k] += c * c * w;
                total[k] += w;
            }
        }
    }
    vec3 painted = vec3(0.0);
    float weights = 0.0;
    for (int k = 0; k < 8; ++k)
    {
        vec3 mean = sum[k] / total[k];
        float spread = max(dot(sq[k] / total[k] - mean * mean, vec3(1.0)), 0.0);
        float weight = 1.0 / pow(spread * 400.0 + 0.02, 4.0);
        painted += mean * weight;
        weights += weight;
    }
    return painted / weights;
}

// The colour of a textured surface under the scene's setting. plain is the texture read
// the usual way. The caller multiplies by its tint afterwards.
vec3 surfaceAlbedo(float code, vec3 plain, vec2 uv)
{
    if (surfaceMode(code) > 0.5)
    {
        return washedAlbedo(uv);
    }
    return plain;
}
