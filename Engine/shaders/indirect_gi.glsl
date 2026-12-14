// Diffuse indirect. Four hemisphere rays a pixel, twelve steps, up to the reach passed in.
// A hit reads the direct HDR. When addPrevious is on, the same hit also adds the previous
// pass of this frame: albedo times the diffuse weight times what that pass gathered.
// - The rays of a pixel are 4 of 64 cosine-weighted directions. Which 4 follows a pattern
//   that repeats every 4x4 pixels of the pass, so a 4x4 block holds all 64, and the apply
//   step averages such a block (indirect_filter.glsl). No temporal history.
// - A ray hits where the surface on screen is in front of it by less than the thickness, in
//   world units, and faces it. A surface further in front hides the ray and tells nothing.
// - The result is the mean radiance of the four rays, a ray that hits nothing counting as
//   black. The mean radiance of a cosine-weighted hemisphere is the irradiance over pi, so
//   albedo times the result is the light a diffuse surface sends back.

// Where the lit picture is read for a G-buffer uv. WebGPU's lit picture runs its rows the
// other way from its G-buffer and defines this before the include.
#ifndef MH_LIT_UV
#define MH_LIT_UV(uv) (uv)
#endif
// Where the bent normal is read for a G-buffer uv. WebGPU draws it with its screen masks, in
// the lit picture's rows.
#ifndef MH_BENT_UV
#define MH_BENT_UV(uv) (uv)
#endif

const int kIndirectRays = 4;
const int kIndirectSteps = 12;
// How far in front of a ray a surface may be and still be what the ray hit: this much, plus
// this share of the step that reached it.
const float kIndirectThickness = 0.3;
const float kIndirectThicknessPerStep = 0.75;
const float kIndirectGoldenAngle = 2.39996323;
// The 4x4 ordered pattern: which 16th of the 64 directions a pixel takes.
const float kIndirectPattern[16] = float[](
    0.0, 8.0, 2.0, 10.0, 12.0, 4.0, 14.0, 6.0, 3.0, 11.0, 1.0, 9.0, 15.0, 7.0, 13.0, 5.0);

vec3 indirectUvDepth(vec4 clip, int vulkanClip)
{
    vec3 ndc = clip.xyz / clip.w;
    if (vulkanClip != 0)
    {
        return vec3(ndc.x * 0.5 + 0.5, (1.0 - ndc.y) * 0.5, ndc.z);
    }
    return vec3(ndc.xy * 0.5 + 0.5, ndc.z * 0.5 + 0.5);
}

vec3 indirectUnproject(vec2 uv, float depth, mat4 invViewProj, int vulkanClip)
{
    vec4 clip;
    if (vulkanClip != 0)
    {
        clip = vec4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0);
    }
    else
    {
        clip = vec4(uv * 2.0 - 1.0, depth * 2.0 - 1.0, 1.0);
    }
    vec4 world = invViewProj * clip;
    return world.xyz / world.w;
}

vec3 indirectGather(
    vec2 uv,
    mat4 invViewProj,
    float addPrevious,
    float metallicInAlpha,
    float reach,
    int vulkanClip)
{
    float depth = textureLod(uDepth, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        return vec3(0.0);
    }

    vec3 N = unpackNormal(textureLod(uNormal, uv, 0.0));
    vec3 bentStored = textureLod(uBentNormal, MH_BENT_UV(uv), 0.0).rgb;
    if (dot(bentStored, bentStored) > 0.0001)
    {
        N = normalize(bentStored * 2.0 - 1.0);
    }
    vec3 worldPos = indirectUnproject(uv, depth, invViewProj, vulkanClip);
    vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 T = normalize(cross(up, N));
    vec3 B = cross(N, T);
    mat4 viewProj = inverse(invViewProj);
    float span = reach > 0.0 ? reach : 12.0;

    ivec2 cell = ivec2(gl_FragCoord.xy) & 3;
    float slot = kIndirectPattern[cell.x + cell.y * 4];

    vec3 sum = vec3(0.0);
    for (int ray = 0; ray < kIndirectRays; ++ray)
    {
        // Direction number 0..63 on a sunflower disc, lifted onto the hemisphere.
        float number = float(ray) * 16.0 + slot;
        float disc = (number + 0.5) / 64.0;
        float angle = number * kIndirectGoldenAngle;
        float radius = sqrt(disc);
        vec3 dir = normalize(T * (radius * cos(angle)) + B * (radius * sin(angle)) + N * sqrt(1.0 - disc));
        vec3 origin = worldPos + dir * 0.05;
        vec4 startClip = viewProj * vec4(origin, 1.0);
        vec4 endClip = viewProj * vec4(worldPos + dir * span, 1.0);
        if (startClip.w <= 0.0)
        {
            continue;
        }
        vec3 lastPos = origin;
        for (int step = 1; step <= kIndirectSteps; ++step)
        {
            float t = float(step) / float(kIndirectSteps);
            t = t * t;
            vec4 clip = mix(startClip, endClip, t);
            if (clip.w <= 0.05)
            {
                break;
            }
            vec3 sampleUvd = indirectUvDepth(clip, vulkanClip);
            if (sampleUvd.x <= 0.001 || sampleUvd.y <= 0.001 || sampleUvd.x >= 0.999 || sampleUvd.y >= 0.999)
            {
                break;
            }
            vec3 rayPos = indirectUnproject(sampleUvd.xy, sampleUvd.z, invViewProj, vulkanClip);
            float stepLength = distance(rayPos, lastPos);
            lastPos = rayPos;
            float sceneDepth = textureLod(uDepth, sampleUvd.xy, 0.0).r;
            if (sceneDepth <= 0.0001 || sceneDepth < sampleUvd.z)
            {
                continue;
            }
            // The surface on screen and the ray are on one line from the eye: their distance
            // is how far in front of the ray the surface is.
            vec3 scenePos = indirectUnproject(sampleUvd.xy, sceneDepth, invViewProj, vulkanClip);
            if (distance(scenePos, rayPos) > kIndirectThickness + kIndirectThicknessPerStep * stepLength)
            {
                continue;
            }
            vec3 hitN = unpackNormal(textureLod(uNormal, sampleUvd.xy, 0.0));
            if (dot(hitN, -dir) <= 0.0)
            {
                continue;
            }
            vec3 radiance = textureLod(uLit, MH_LIT_UV(sampleUvd.xy), 0.0).rgb;
            if (addPrevious > 0.5)
            {
                vec4 hitAlbedo = textureLod(uAlbedo, sampleUvd.xy, 0.0);
                float weight = 1.0;
                if (metallicInAlpha > 0.5)
                {
                    weight = 1.0 - clamp(hitAlbedo.a, 0.0, 1.0);
                }
                radiance += hitAlbedo.rgb * weight * textureLod(uHistory, sampleUvd.xy, 0.0).rgb;
            }
            sum += radiance;
            break;
        }
    }
    return sum * (1.0 / float(kIndirectRays));
}
