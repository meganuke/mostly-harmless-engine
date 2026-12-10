// The scene's light shafts (LightShafts.h). The parent defines MH_SHAFTS(i), the four vec4
// of the shafts block, and MH_SHAFT_VULKAN_DEPTH (true where the maps store depth 0..1 as
// Vulkan and WebGPU do, false on OpenGL), and includes directional_cascade.glsl (with the
// MH_SHADOW_* macros of its atlas), fog.glsl (with MH_FOG) and light_shafts_upsample.glsl
// (kShaftOpenRay) first: OpenGL includes one level deep, so the parent lists every one.
//   0  xyz = unit vector toward the sun, w = the first map of its cascades (slot * 6)
//   1  rgb = the sun's colour times its intensity and the shafts' intensity, w = density
//   2  x = distance, y = anisotropy, z = steps, w = 1 when the air follows the fog's height
//   3  xyz = the camera's position, w = the frame number that turns the step noise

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

// The light the air scatters toward the camera along the ray from the camera through dir,
// a unit vector, over rayLength metres (to the surface, or kShaftOpenRay). pixel turns the
// start of the steps, so neighbouring pixels sample between each other's steps; the
// upsample and, under TAA, the resolve average the grain away.
vec3 mhLightShafts(vec3 dir, float rayLength, vec2 pixel)
{
    vec3 L = MH_SHAFTS(0).xyz;
    int base = int(MH_SHAFTS(0).w + 0.5);
    float far = min(rayLength, MH_SHAFTS(2).x);
    int steps = int(MH_SHAFTS(2).z + 0.5);
    if (far <= 0.0 || steps <= 0)
    {
        return vec3(0.0);
    }
    float stepLength = far / float(steps);
    float jitter = shadowPixelNoise(pixel + 5.588238 * MH_SHAFTS(3).w);
    // Henyey-Greenstein, times 4 pi so that 0 is 1 every way and the lobe averages 1.
    float g = MH_SHAFTS(2).y;
    float towardSun = dot(dir, L);
    float phase = (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * towardSun, 0.0001), 1.5);
    float density = MH_SHAFTS(1).w;
    bool followHeight = MH_SHAFTS(2).w > 0.5;
    vec3 camera = MH_SHAFTS(3).xyz;
    float optical = 0.0;
    float scattered = 0.0;
    for (int i = 0; i < 64; ++i)
    {
        if (i >= steps)
        {
            break;
        }
        float t = (float(i) + jitter) * stepLength;
        vec3 p = camera + dir * t;
        float here = density;
        if (followHeight)
        {
            // The height fog's own profile: the density at its height, thinner above,
            // thicker below, up to e^3.
            here *= exp(clamp(-MH_FOG(2).y * (p.y - MH_FOG(2).x), -60.0, 3.0));
        }
        float lit = mhShaftLit(base, p, L);
        // The scene's fog between the camera and p hides what scatters there.
        float seen = 1.0 - mhFogOpacity(p, false);
        scattered += lit * here * stepLength * exp(-optical) * seen;
        optical += here * stepLength;
    }
    return MH_SHAFTS(1).rgb * phase * scattered;
}
