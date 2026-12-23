// The scene's fog (Fog.h). The parent defines MH_FOG(i) before the include: the nineteen
// vec4 of the fog block.
//   0      x = mode (0 off, 1 linear, 2 exponential, 3 exponential squared, 4 height),
//          y = density, z = start, w = end
//   1      rgb = colour, a = 0 the colour alone, 1 times the sky's three colours,
//          2 times the sky picture's light
//   2      x = height, y = heightFalloff, z = maxOpacity, w = 1 when the background fogs
//   3      xyz = camera position, w = cosine of the sky picture's turn
//   4      xyz = camera forward, w = sine of that turn
//   5      xyz = toward the sun (zero without a glow), w = the glow's focus
//   6      rgb = the sun glow's colour
//   7..9   the sky's zenith, horizon and ground (the fog reads no ground: below the
//          horizon it takes the sky's colour at the horizon)
//   10..18 the sky picture's nine harmonics
// fogOpacity in Fog.h is the same arithmetic on the CPU.

bool mhFogOn()
{
    return MH_FOG(0).x > 0.5;
}

// How much of a point the fog covers, 0 to 1. background: a ray that leaves the scene
// through worldPos, with no surface at its end.
float mhFogOpacity(vec3 worldPos, bool background)
{
    int mode = int(MH_FOG(0).x + 0.5);
    if (mode <= 0)
    {
        return 0.0;
    }
    vec3 ray = worldPos - MH_FOG(3).xyz;
    float maxOpacity = MH_FOG(2).z;
    float density = MH_FOG(0).y;
    if (mode < 4)
    {
        // Unity's three: the depth along the view, and the background left clear.
        if (background)
        {
            return 0.0;
        }
        float depth = max(dot(ray, MH_FOG(4).xyz), 0.0);
        float visible;
        if (mode == 1)
        {
            visible = clamp((MH_FOG(0).w - depth) / (MH_FOG(0).w - MH_FOG(0).z), 0.0, 1.0);
        }
        else if (mode == 2)
        {
            visible = exp(-density * depth);
        }
        else
        {
            float k = density * depth;
            visible = exp(-k * k);
        }
        return min(1.0 - visible, maxOpacity);
    }
    float dist = length(ray);
    if (!(density > 0.0) || dist < 0.000001)
    {
        return 0.0;
    }
    vec3 dir = ray / dist;
    float start = MH_FOG(0).z;
    float span = dist - start;
    if (!background && span <= 0.0)
    {
        return 0.0;
    }
    // The density where the ray enters the fog, at start metres, and the integral of
    // density * e^(-falloff * rise) along it.
    float originY = MH_FOG(3).y + dir.y * start;
    float falloff = MH_FOG(2).y;
    float atOrigin = density * exp(min(-falloff * (originY - MH_FOG(2).x), 60.0));
    float k = falloff * dir.y;
    float optical;
    if (background)
    {
        if (k <= 0.00001)
        {
            return maxOpacity;
        }
        optical = atOrigin / k;
    }
    else
    {
        float x = max(k * span, -60.0);
        float term = abs(x) > 0.0001 ? (1.0 - exp(-x)) / x : 1.0 - 0.5 * x;
        optical = atOrigin * span * term;
    }
    return min(1.0 - exp(-optical), maxOpacity);
}

// The fog's colour seen along dir, a unit vector from the camera, in its two parts: what
// the sky gives it, or its own colour, and the sun's glow. The light shafts' march shades
// each by its own light (light_shafts.glsl).
void mhFogColorParts(vec3 dir, out vec3 ambient, out vec3 glow)
{
    vec3 color = MH_FOG(1).rgb;
    float source = MH_FOG(1).a;
    // The fog is lit by the sky, not by the ground: below the horizon it takes the sky's
    // colour at the horizon of that heading, so far land seen from above fades into haze.
    vec3 up = vec3(dir.x, max(dir.y, 0.0), dir.z);
    float upLength = length(up);
    up = upLength > 0.0001 ? up / upLength : vec3(1.0, 0.0, 0.0);
    if (source > 1.5)
    {
        // The picture's light along that direction, turned as the picture is (sky.glsl).
        float c = MH_FOG(3).w;
        float s = MH_FOG(4).w;
        vec3 n = vec3(c * up.x - s * up.z, up.y, c * up.z + s * up.x);
        vec3 light = MH_FOG(10).rgb + MH_FOG(11).rgb * n.y + MH_FOG(12).rgb * n.z + MH_FOG(13).rgb * n.x +
                     MH_FOG(14).rgb * (n.x * n.y) + MH_FOG(15).rgb * (n.y * n.z) +
                     MH_FOG(16).rgb * (3.0 * n.z * n.z - 1.0) + MH_FOG(17).rgb * (n.x * n.z) +
                     MH_FOG(18).rgb * (n.x * n.x - n.y * n.y);
        color *= max(light, vec3(0.0));
    }
    else if (source > 0.5)
    {
        // The sky's colours over the vertical, as sky.glsl draws them above the horizon.
        color *= mix(MH_FOG(8).rgb, MH_FOG(7).rgb, sqrt(up.y));
    }
    ambient = color;
    glow = vec3(0.0);
    vec3 sun = MH_FOG(5).xyz;
    if (dot(sun, sun) > 0.5)
    {
        glow = MH_FOG(6).rgb * pow(max(dot(dir, sun), 0.0), MH_FOG(5).w);
    }
}

// The fog's colour seen along dir, a unit vector from the camera.
vec3 mhFogColor(vec3 dir)
{
    vec3 ambient;
    vec3 glow;
    mhFogColorParts(dir, ambient, glow);
    return ambient + glow;
}

// The fog over a point: rgb its colour, a how much of the point it covers.
vec4 mhFog(vec3 worldPos, bool background)
{
    if (!mhFogOn())
    {
        return vec4(0.0);
    }
    vec3 ray = worldPos - MH_FOG(3).xyz;
    float dist = length(ray);
    vec3 dir = dist > 0.000001 ? ray / dist : MH_FOG(4).xyz;
    return vec4(mhFogColor(dir), mhFogOpacity(worldPos, background));
}

// A colour that ends the frame where it is drawn: a lit surface or the background.
vec3 mhFogApply(vec3 color, vec3 worldPos, bool background)
{
    vec4 fog = mhFog(worldPos, background);
    return mix(color, fog.rgb, fog.a);
}

// What a transparent draw writes, by how it blends into what is behind (already fogged):
//   0  premultiplied alpha (ONE, ONE_MINUS_SRC_ALPHA) or opaque: its own share of the fog
//   1  added (ONE, ONE): the fog only takes away
//   2  multiplied (dst * src): the factor goes back toward 1
//   3  none: a draw that shows the scene behind it, such as a distortion
vec4 mhFogForward(vec4 color, vec3 worldPos, int blend)
{
    if (blend == 3 || !mhFogOn())
    {
        return color;
    }
    vec4 fog = mhFog(worldPos, false);
    if (blend == 1)
    {
        return vec4(color.rgb * (1.0 - fog.a), color.a);
    }
    if (blend == 2)
    {
        return vec4(mix(color.rgb, vec3(1.0), fog.a), color.a);
    }
    return vec4(color.rgb * (1.0 - fog.a) + fog.rgb * (fog.a * color.a), color.a);
}
