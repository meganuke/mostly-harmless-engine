// 16x16 slices side by side. Height is the lattice size. Blue selects the slice.

vec3 fetchGradeLut(sampler2D lut, float n, float x, float y, float z)
{
    return texelFetch(lut, ivec2(int(z) * int(n) + int(x), int(y)), 0).rgb;
}

vec3 sampleGradeLut(sampler2D lut, vec3 color)
{
    float n = float(textureSize(lut, 0).y);
    color = clamp(color, 0.0, 1.0);
    vec3 coord = color * (n - 1.0);
    vec3 i0 = floor(coord);
    vec3 frac = coord - i0;
    vec3 i1 = min(i0 + 1.0, vec3(n - 1.0));

    vec3 c00 = mix(fetchGradeLut(lut, n, i0.x, i0.y, i0.z), fetchGradeLut(lut, n, i1.x, i0.y, i0.z), frac.x);
    vec3 c10 = mix(fetchGradeLut(lut, n, i0.x, i1.y, i0.z), fetchGradeLut(lut, n, i1.x, i1.y, i0.z), frac.x);
    vec3 c01 = mix(fetchGradeLut(lut, n, i0.x, i0.y, i1.z), fetchGradeLut(lut, n, i1.x, i0.y, i1.z), frac.x);
    vec3 c11 = mix(fetchGradeLut(lut, n, i0.x, i1.y, i1.z), fetchGradeLut(lut, n, i1.x, i1.y, i1.z), frac.x);
    return mix(mix(c00, c10, frac.y), mix(c01, c11, frac.y), frac.z);
}

vec3 applyGradeLut(sampler2D lut, vec3 color, float enabled)
{
    if (!(enabled > 0.5))
    {
        return color;
    }
    if (!(float(textureSize(lut, 0).y) > 1.0))
    {
        return color;
    }
    return sampleGradeLut(lut, color);
}

// sRGB's curve, the one the target puts on the tonemap's linear colour, and back.
vec3 gradeEncodeSrgb(vec3 linear)
{
    linear = clamp(linear, 0.0, 1.0);
    return mix(linear * 12.92, 1.055 * pow(linear, vec3(1.0 / 2.4)) - 0.055, step(vec3(0.0031308), linear));
}

vec3 gradeDecodeSrgb(vec3 shown)
{
    shown = clamp(shown, 0.0, 1.0);
    return mix(shown / 12.92, pow((shown + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), shown));
}

// The scene's own grade (ColorGrade.h), over the colour the engine's table gave, crossed
// to its second table (Scene::gradeBlend) as sceneGradeBind (Render/SceneGrade.h) hands it
// over: the first table's colour mixed toward the second's by blend, and strength of that
// over the colour. With no first table the neutral strip is bound in its place, so the
// cross starts from the picture. Any N works: the height of a strip is its lattice.
//
// The tables, and both mixes, work on the colour as the screen shows it: sRGB-encoded, as
// a capture of the game is in a paint program. That is what makes the recipe of the
// neutral strip hold: grade it beside a capture, and the strip that comes out gives the
// game the same look. The colour comes in linear and goes out linear, since the target
// encodes after the pass.
vec3 applySceneGradeBlend(sampler2D lut, sampler2D blendLut, vec3 color, float strength, float blend)
{
    if (!(strength > 0.0))
    {
        return color;
    }
    if (!(float(textureSize(lut, 0).y) > 1.0))
    {
        return color;
    }
    vec3 shown = gradeEncodeSrgb(color);
    vec3 graded = sampleGradeLut(lut, shown);
    if (blend > 0.0 && float(textureSize(blendLut, 0).y) > 1.0)
    {
        graded = mix(graded, sampleGradeLut(blendLut, shown), min(blend, 1.0));
    }
    return gradeDecodeSrgb(mix(shown, graded, min(strength, 1.0)));
}
