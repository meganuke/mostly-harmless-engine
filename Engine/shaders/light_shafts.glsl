// The scene's light shafts (LightShafts.h). The parent defines MH_SHAFTS(i), the eight vec4
// of the shafts block, and MH_SHAFT_VULKAN_DEPTH (true where the maps store depth 0..1 as
// Vulkan and WebGPU do, false on OpenGL), and includes directional_cascade.glsl (with the
// MH_SHADOW_* macros of its atlas), cube_shadow.glsl, light_vector.glsl, fog.glsl (with
// MH_FOG) and light_shafts_upsample.glsl (kShaftOpenRay) first: OpenGL includes one level
// deep, so the parent lists every one. It also defines how the frame's lights are read, each
// by the light's index: MH_SHAFT_LIGHT_POS_TYPE, MH_SHAFT_LIGHT_COLOR,
// MH_SHAFT_LIGHT_DIR_RANGE, MH_SHAFT_LIGHT_SPOT and MH_SHAFT_LIGHT_SHADOW, the five vec4 the
// lighting shaders read.
//   0  xyz = unit vector toward the sun, w = the first map of its cascades (slot * 6), or -1
//      with no sun that casts
//   1  rgb = the sun's colour times its intensity and the shafts' intensity, w = density
//   2  x = distance, y = anisotropy, z = steps, w = 1 when the air follows the fog's height
//   3  xyz = the camera's position, w = the frame number that turns the step noise
//   4  the indices of the first four point and spot lights that light the air or the fog,
//      -1 for none
//   5  xy = the fifth and sixth, z = 1 + the sky occluder's map (0 for none), w = how much
//      of its light the fog loses where that light does not reach (0: none)
//   6  how much of each of the first four the air scatters
//   7  xy = the same for the fifth and sixth, z = how much of those lights' light the fog
//      takes (0: none), w = the steps of a point or spot light, plus 64 when the sun's maps
//      shade the fog's glow

// Whether the sun reaches p: one hardware compare in the finest of its cascades that holds
// p, 1 outside all three. The point moves a texel toward the light, as a receiver facing
// the light does (shadowMapPlace with the normal on the light).
float mhShaftLit(int base, vec3 p, vec3 L)
{
    for (int c = 0; c < 3; ++c)
    {
        float lit = sampleShadowCascadeDisk(
            MH_SHADOW_MATRIX(base + c), MH_SHADOW_TILE(base + c), p, L, L, 1, 0.0, 0.0, MH_SHAFT_VULKAN_DEPTH);
        if (lit >= 0.0)
        {
            return lit;
        }
    }
    return 1.0;
}

// Whether the sky is open over p: one compare in the sky occluder's map, the scene seen
// from above (sky_visibility.glsl). 1 outside the map.
float mhShaftSkyOpen(int map, vec3 p)
{
    vec3 up = vec3(0.0, 1.0, 0.0);
    float open = sampleShadowCascadeDisk(
        MH_SHADOW_MATRIX(map), MH_SHADOW_TILE(map), p, up, up, 1, 0.0, 0.0, MH_SHAFT_VULKAN_DEPTH);
    return open < 0.0 ? 1.0 : open;
}

// Henyey-Greenstein, times 4 pi so that 0 is 1 every way and the lobe averages 1. toward is
// the cosine between the ray and the way to the light.
float mhShaftPhase(float g, float toward)
{
    return (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * toward, 0.0001), 1.5);
}

// How thick the air is at p. Under a height fog, the fog's own profile: the density at its
// height, thinner above, thicker below, up to e^3.
float mhShaftAir(vec3 p)
{
    float here = MH_SHAFTS(1).w;
    if (MH_SHAFTS(2).w > 0.5)
    {
        here *= exp(clamp(-MH_FOG(2).y * (p.y - MH_FOG(2).x), -60.0, 3.0));
    }
    return here;
}

// The light of the sun the air scatters toward the camera along the ray from the camera
// through dir, a unit vector, over rayLength metres (to the surface, or kShaftOpenRay).
// ofFog is what the fog along that ray loses: the light it was given and does not get, under
// 0. pixel turns the start of the steps, so neighbouring pixels sample between each other's
// steps; the upsample and, under TAA, the resolve average the grain away.
vec3 mhSunShafts(vec3 dir, float rayLength, vec2 pixel, out vec3 ofFog)
{
    ofFog = vec3(0.0);
    vec3 L = MH_SHAFTS(0).xyz;
    int base = int(floor(MH_SHAFTS(0).w + 0.5));
    vec3 sunLight = MH_SHAFTS(1).rgb;
    float density = MH_SHAFTS(1).w;
    bool beams = base >= 0 && density > 0.0 && dot(sunLight, sunLight) > 0.0;
    // The fog's shade. The fog pass gave the fog its whole colour over the part of the ray
    // the fog covers; each step takes back the share of the part it stands for whose light
    // does not reach it: the glow where the sun is hidden, the rest where the sky is
    // blocked.
    float shade = MH_SHAFTS(5).w;
    bool shaded = shade > 0.0 && mhFogOn();
    if (!beams && !shaded)
    {
        return vec3(0.0);
    }
    float far = min(rayLength, MH_SHAFTS(2).x);
    int steps = int(MH_SHAFTS(2).z + 0.5);
    if (far <= 0.0 || steps <= 0)
    {
        return vec3(0.0);
    }
    int skyMap = int(MH_SHAFTS(5).z + 0.5) - 1;
    vec3 ambient = vec3(0.0);
    vec3 glow = vec3(0.0);
    if (shaded)
    {
        mhFogColorParts(dir, ambient, glow);
        if (skyMap < 0)
        {
            ambient = vec3(0.0);
        }
        if (MH_SHAFTS(7).w < 63.5 || base < 0)
        {
            glow = vec3(0.0);
        }
    }
    float stepLength = far / float(steps);
    float jitter = shadowPixelNoise(pixel + 5.588238 * MH_SHAFTS(3).w);
    float phase = mhShaftPhase(MH_SHAFTS(2).y, dot(dir, L));
    vec3 camera = MH_SHAFTS(3).xyz;
    float optical = 0.0;
    float scattered = 0.0;
    float covered = 0.0;
    vec3 dark = vec3(0.0);
    for (int i = 0; i < 64; ++i)
    {
        if (i >= steps)
        {
            break;
        }
        float t = (float(i) + jitter) * stepLength;
        vec3 p = camera + dir * t;
        float here = mhShaftAir(p);
        float lit = base >= 0 ? mhShaftLit(base, p, L) : 1.0;
        // The scene's fog between the camera and p hides what scatters there.
        float fogged = mhFogOpacity(p, false);
        scattered += lit * here * stepLength * exp(-optical) * (1.0 - fogged);
        optical += here * stepLength;
        if (shaded)
        {
            float part = max(fogged - covered, 0.0);
            covered = max(covered, fogged);
            float open = skyMap >= 0 ? mhShaftSkyOpen(skyMap, p) : 1.0;
            dark += part * (ambient * (1.0 - open) + glow * (1.0 - lit));
        }
    }
    ofFog = -shade * dark;
    return sunLight * phase * scattered;
}

// One of the six values two vectors of the block hold, four and two.
float mhShaftPick(vec4 first, vec4 second, int n)
{
    return n == 0 ? first.x : (n == 1 ? first.y : (n == 2 ? first.z : (n == 3 ? first.w : (n == 4 ? second.x : second.y))));
}

// Where the ray from a point, from away from a sphere's middle, through dir, enters and
// leaves the sphere, in metres along it. x over y: it misses.
vec2 mhShaftSphere(vec3 from, vec3 dir, float radius)
{
    float b = dot(from, dir);
    float d = b * b - (dot(from, from) - radius * radius);
    if (d <= 0.0)
    {
        return vec2(1.0, -1.0);
    }
    float s = sqrt(d);
    return vec2(-b - s, -b + s);
}

// Whether light i, a point light (type 0) or a spot, reaches p, a point of the air: one
// compare in its map, the point moved toward the light as a surface there would be. 1 for a
// light that casts no shadow.
float mhShaftLocalLit(int i, int type, vec3 p, vec3 lightPos, float range, vec3 L)
{
    vec4 shadow = MH_SHAFT_LIGHT_SHADOW(i);
    float strength = clamp(shadow.y, 0.0, 1.0);
    if (MH_SHAFT_LIGHT_SPOT(i).z < 0.5 || shadow.w < 0.0 || strength <= 0.0)
    {
        return 1.0;
    }
    int base = int(shadow.w + 0.5) * 6;
    float lit;
    if (type == 0)
    {
        vec3 from = p - lightPos;
        float texel = mhCubeTexelWorld(from, shadowTileTexels(MH_SHADOW_TILE(base)));
        float nearer = max(length(from) - texel * kShadowCubeDepthBiasTexels, 0.0);
        lit = mhCubeTap(lightPos, from, nearer / max(range, 0.001), base);
    }
    else
    {
        lit = sampleShadowCascadeDisk(
            MH_SHADOW_MATRIX(base), MH_SHADOW_TILE(base), p, L, L, 1, 0.0, 0.0, MH_SHAFT_VULKAN_DEPTH);
        lit = lit < 0.0 ? 1.0 : lit;
    }
    return mix(1.0, lit, strength);
}

// The light of the point and spot lights the air scatters toward the camera along the same
// ray. Each of them is walked over the part of the ray inside its reach alone, so a small
// light gets all its steps: its sphere, and for a spot the smallest sphere that holds its
// cone as well. ofFog is what the fog along the ray takes of the same lights: each step's
// share of the fog (the rise of its cover since the step before), lit as a surface there
// would be.
vec3 mhLocalShafts(vec3 dir, float rayLength, vec2 pixel, out vec3 ofFog)
{
    ofFog = vec3(0.0);
    int steps = int(mod(MH_SHAFTS(7).w, 64.0) + 0.5);
    float far = min(rayLength, MH_SHAFTS(2).x);
    bool air = MH_SHAFTS(1).w > 0.0;
    float fogGlow = mhFogOn() ? MH_SHAFTS(7).z : 0.0;
    if (far <= 0.0 || steps <= 0 || (!air && fogGlow <= 0.0))
    {
        return vec3(0.0);
    }
    vec3 camera = MH_SHAFTS(3).xyz;
    float g = MH_SHAFTS(2).y;
    vec3 total = vec3(0.0);
    for (int n = 0; n < 6; ++n)
    {
        float amount = air ? mhShaftPick(MH_SHAFTS(6), MH_SHAFTS(7), n) : 0.0;
        float index = mhShaftPick(MH_SHAFTS(4), MH_SHAFTS(5), n);
        // The list has no gaps.
        if (index < 0.0)
        {
            break;
        }
        if (amount <= 0.0 && fogGlow <= 0.0)
        {
            continue;
        }
        int i = int(index + 0.5);
        vec4 posType = MH_SHAFT_LIGHT_POS_TYPE(i);
        vec4 dirRange = MH_SHAFT_LIGHT_DIR_RANGE(i);
        vec2 spot = MH_SHAFT_LIGHT_SPOT(i).xy;
        int type = int(posType.w);
        float range = max(dirRange.w, 0.0001);
        vec2 span = mhShaftSphere(camera - posType.xyz, dir, range);
        float t0 = max(span.x, 0.0);
        float t1 = min(span.y, far);
        if (type == 2 && spot.y > 0.0)
        {
            // The cone of half angle a out to the range lies in the sphere through its tip
            // and its rim up to 45 degrees, and past that in the one its rim is the middle of.
            float c = min(spot.y, 1.0);
            float along = c >= 0.7071 ? range / (2.0 * c) : range * c;
            float radius = c >= 0.7071 ? along : range * sqrt(1.0 - c * c);
            vec2 cone = mhShaftSphere(camera - (posType.xyz + normalize(dirRange.xyz) * along), dir, radius);
            t0 = max(t0, cone.x);
            t1 = min(t1, cone.y);
        }
        if (t1 <= t0)
        {
            continue;
        }
        // The air between the camera and the light's reach fades what scatters in it.
        float optical = 0.0;
        for (int k = 0; k < 4; ++k)
        {
            optical += mhShaftAir(camera + dir * (t0 * (float(k) + 0.5) * 0.25)) * (t0 * 0.25);
        }
        float stepLength = (t1 - t0) / float(steps);
        float jitter = shadowPixelNoise(pixel + 5.588238 * MH_SHAFTS(3).w + 17.0 * float(n + 1));
        float scattered = 0.0;
        float glowed = 0.0;
        // How much the fog covers where the walk begins: what a step adds to it is its share.
        float covered = fogGlow > 0.0 ? mhFogOpacity(camera + dir * t0, false) : 0.0;
        for (int k = 0; k < 32; ++k)
        {
            if (k >= steps)
            {
                break;
            }
            vec3 p = camera + dir * (t0 + (float(k) + jitter) * stepLength);
            float here = mhShaftAir(p);
            float fogged = mhFogOpacity(p, false);
            float part = max(fogged - covered, 0.0);
            covered = max(covered, fogged);
            vec3 L;
            float atten;
            mhLightVector(type, posType.xyz, dirRange.xyz, range, spot, p, L, atten);
            if (atten > 0.0)
            {
                float lit = mhShaftLocalLit(i, type, p, posType.xyz, range, L);
                scattered += lit * atten * mhShaftPhase(g, dot(dir, L)) * here * stepLength * exp(-optical) * (1.0 - fogged);
                glowed += lit * atten * part;
            }
            optical += here * stepLength;
        }
        vec4 light = MH_SHAFT_LIGHT_COLOR(i);
        total += light.rgb * light.a * amount * scattered;
        // A fog that sends the light it takes the same every way sends a quarter of what a
        // white surface facing the lamp there would: that is a lightGlow of 1.
        ofFog += light.rgb * light.a * (0.25 * fogGlow) * glowed;
    }
    return total;
}

// What the march writes for a pixel. light: what the pass that follows adds to the lit
// picture, the light the air scatters along the ray, the sun's and the point and spot
// lights', and what the fog along it loses and takes. fogPicture: that last part alone in
// rgb, and in alpha how much the fog covers where the march ends, for the draws in front of
// what this pixel shows, which fog themselves and take their share of it (fog.glsl,
// mhFogLit).
void mhLightShafts(vec3 dir, float rayLength, vec2 pixel, out vec3 light, out vec4 fogPicture)
{
    vec3 lost;
    vec3 taken;
    vec3 air = mhSunShafts(dir, rayLength, pixel, lost) + mhLocalShafts(dir, rayLength, pixel, taken);
    vec3 ofFog = lost + taken;
    float end = min(rayLength, MH_SHAFTS(2).x);
    float cover = mhFogOn() && end > 0.0 ? mhFogOpacity(MH_SHAFTS(3).xyz + dir * end, false) : 0.0;
    fogPicture = vec4(ofFog, cover);
    // A background the fog leaves clear was given no fog: there is none to take the shade
    // from. What the fog before it takes of the lamps is light all the same, and is added
    // there as it is before a surface: a lamp's glow does not end at the edge of a wall.
    bool clear = rayLength >= kShaftOpenRay && MH_FOG(0).x < 3.5;
    light = air + (clear ? taken : ofFog);
}
