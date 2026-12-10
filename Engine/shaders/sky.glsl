// The scene sky and the image-based light it gives (Sky.h). The parent defines
// MH_SKY(i) before the include: the twenty vec4 of the sky block.
//   0  zenith rgb,  a = 1 when the sky is on
//   1  horizon rgb, a = cosine of the sun disc radius (2 when there is no disc)
//   2  ground rgb,  a = how much of the sky lights the scene
//   3  unit vector toward the sun (zero without a directional light),
//      a = 1 + the cube slot of the sky occluder (sky_visibility.glsl), 0 without one
//   4  sun disc radiance rgb
//   5..8  the sky occluder's shadow matrix
//   9  x = 1 when the sky is a picture, y = the cube level blurred for roughness 0.2,
//      z = the last level, w = the level the camera's view reads
//   10 x, y = cosine and sine of the picture's turn about +Y, z = intensity
//   11..19 the picture's diffuse light, nine harmonics (SkyImageInfo)
// Without a picture every function is closed form. With one, the light comes from the
// harmonics, and the colour behind the scene and the reflections from the cube, which the
// parent declares and names MH_SKY_CUBE before the include. A parent that does not name it
// keeps the three colours for those two.

bool mhSkyOn()
{
    return MH_SKY(0).a > 0.5;
}

// The sky has a picture. Only its light can be read without MH_SKY_CUBE.
bool mhSkyPictureOn()
{
    return MH_SKY(9).x > 0.5;
}

// A direction in the picture's own axes: turned back by the picture's turn about +Y. The
// sign is Unity's: at a Rotation of 90 what a Unity skybox shows toward -Z, this shows too.
vec3 mhSkyPictureDir(vec3 dir)
{
    float c = MH_SKY(10).x;
    float s = MH_SKY(10).y;
    return vec3(c * dir.x - s * dir.z, dir.y, c * dir.z + s * dir.x);
}

// The picture's diffuse light on a surface facing N, before the ambient intensity: the
// radiance that multiplies a base colour.
vec3 mhSkyPictureLight(vec3 N)
{
    vec3 n = mhSkyPictureDir(N);
    vec3 light = MH_SKY(11).rgb + MH_SKY(12).rgb * n.y + MH_SKY(13).rgb * n.z + MH_SKY(14).rgb * n.x +
                 MH_SKY(15).rgb * (n.x * n.y) + MH_SKY(16).rgb * (n.y * n.z) +
                 MH_SKY(17).rgb * (3.0 * n.z * n.z - 1.0) + MH_SKY(18).rgb * (n.x * n.z) +
                 MH_SKY(19).rgb * (n.x * n.x - n.y * n.y);
    return max(light, vec3(0.0));
}

#ifdef MH_SKY_CUBE
// The picture along dir at a cube level, times the sky's intensity.
vec3 mhSkyPicture(vec3 dir, float level)
{
    return textureLod(MH_SKY_CUBE, mhSkyPictureDir(dir), clamp(level, 0.0, MH_SKY(9).z)).rgb * MH_SKY(10).z;
}

// The cube level for a roughness: the picture made smaller up to 0.2, then the five
// levels blurred for 0.2, 0.4, 0.6, 0.8 and 1.
float mhSkyPictureLevel(float roughness)
{
    float r = clamp(roughness, 0.0, 1.0);
    float rough = MH_SKY(9).y;
    return r < 0.2 ? rough * (r / 0.2) : rough + (r - 0.2) / 0.2;
}
#endif

// The three colours over the vertical, without the sun. dir is a unit vector.
vec3 mhSkyGradient(vec3 dir)
{
    if (dir.y >= 0.0)
    {
        return mix(MH_SKY(1).rgb, MH_SKY(0).rgb, sqrt(dir.y));
    }
    return mix(MH_SKY(1).rgb, MH_SKY(2).rgb, smoothstep(0.0, 0.2, -dir.y));
}

// The halo around the sun, without the disc. A reflection uses this and leaves
// the disc to the directional light's own highlight.
vec3 mhSkySunGlow(vec3 dir)
{
    vec3 sun = MH_SKY(3).xyz;
    if (dot(sun, sun) < 0.5 || MH_SKY(1).a > 1.5)
    {
        return vec3(0.0);
    }
    float facing = max(dot(dir, sun), 0.0);
    float above = smoothstep(-0.05, 0.05, dir.y);
    float halo = 0.012 * pow(facing, 256.0) + 0.0015 * pow(facing, 12.0);
    return MH_SKY(4).rgb * (halo * above);
}

// What a camera ray that leaves the scene sees: gradient or picture, halo, and disc.
vec3 mhSkyRadiance(vec3 dir)
{
    vec3 color = mhSkyGradient(dir);
#ifdef MH_SKY_CUBE
    if (mhSkyPictureOn())
    {
        color = mhSkyPicture(dir, MH_SKY(9).w);
    }
#endif
    color += mhSkySunGlow(dir);
    vec3 sun = MH_SKY(3).xyz;
    float edge = MH_SKY(1).a;
    if (dot(sun, sun) > 0.5 && edge < 1.5)
    {
        float soft = (1.0 - edge) * 0.25 + 0.00001;
        float disc = smoothstep(edge - soft, edge + soft, dot(dir, sun));
        color += MH_SKY(4).rgb * (disc * smoothstep(-0.02, 0.02, dir.y));
    }
    return color;
}

// Diffuse light on a surface with normal N, as the radiance that multiplies its
// base colour (the same meaning the flat scene ambient has). A hemisphere blend:
// the sky's mean above, the ground's mean below; or the picture's harmonics.
// Scaled by the sky's ambient intensity.
vec3 mhSkyIrradiance(vec3 N)
{
    if (mhSkyPictureOn())
    {
        return mhSkyPictureLight(N) * MH_SKY(2).a;
    }
    vec3 above = mix(MH_SKY(1).rgb, MH_SKY(0).rgb, 0.6);
    vec3 below = mix(MH_SKY(1).rgb, MH_SKY(2).rgb, 0.8);
    return mix(below, above, N.y * 0.5 + 0.5) * MH_SKY(2).a;
}

// Sky seen along a reflected ray R by a surface of this roughness. A mirror sees
// the gradient and the halo. A rough surface sees the hemisphere mean. With a
// picture, the cube level blurred for that roughness.
vec3 mhSkySpecular(vec3 R, float roughness)
{
    float blur = clamp(roughness, 0.0, 1.0);
#ifdef MH_SKY_CUBE
    if (mhSkyPictureOn())
    {
        return (mhSkyPicture(R, mhSkyPictureLevel(blur)) + mhSkySunGlow(R) * (1.0 - blur)) * MH_SKY(2).a;
    }
#endif
    vec3 sharp = (mhSkyGradient(R) + mhSkySunGlow(R) * (1.0 - blur)) * MH_SKY(2).a;
    return mix(sharp, mhSkyIrradiance(R), blur);
}

// Split-sum environment BRDF, the fitted form (Karis, "Physically Based Shading
// on Mobile"): the scale and bias applied to f0 for this roughness and view angle.
vec3 mhSkyEnvBrdf(vec3 f0, float roughness, float nDotV)
{
    const vec4 c0 = vec4(-1.0, -0.0275, -0.572, 0.022);
    const vec4 c1 = vec4(1.0, 0.0425, 1.04, -0.04);
    vec4 r = roughness * c0 + c1;
    float a004 = min(r.x * r.x, exp2(-9.28 * nDotV)) * r.x + r.y;
    vec2 scaleBias = vec2(-1.04, 1.04) * a004 + r.zw;
    return f0 * scaleBias.x + scaleBias.y;
}

// Direction of the camera ray through a pixel, from two points on it. The parent
// unprojects them, since the clip convention differs by backend.
vec3 mhSkyRay(vec3 nearPoint, vec3 farPoint)
{
    vec3 ray = farPoint - nearPoint;
    float len = length(ray);
    return len > 0.000001 ? ray / len : vec3(0.0, 0.0, -1.0);
}

// With the sky off these return the scene's flat value.
vec3 mhSkyAmbient(vec3 N, vec3 flatAmbient)
{
    return mhSkyOn() ? mhSkyIrradiance(N) : flatAmbient;
}

// The same with the sky's visibility at the surface (sky_visibility.glsl). Under cover the
// sky does not reach, and what is left is the scene's flat ambient: the light a room has.
vec3 mhSkyAmbient(vec3 N, vec3 flatAmbient, float visibility)
{
    return mhSkyOn() ? mix(flatAmbient, mhSkyIrradiance(N), visibility) : flatAmbient;
}

#ifdef MH_SKY_WORLD
// Colour behind the scene at this pixel. MH_SKY_WORLD(uv, depth) is the parent's
// unprojection. Two depths give the ray, so an orthographic camera works too.
// The camera depth is reverse-Z: 0.75 is nearer than 0.25.
vec3 mhSkyBehind(vec2 uv, vec3 flatBackground)
{
    if (!mhSkyOn())
    {
        return flatBackground;
    }
    return mhSkyRadiance(mhSkyRay(MH_SKY_WORLD(uv, 0.75), MH_SKY_WORLD(uv, 0.25)));
}
#endif
