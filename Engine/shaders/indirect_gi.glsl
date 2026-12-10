// Diffuse indirect. Four fixed hemisphere rays, twelve steps, up to the
// reach passed in. A hit reads the direct HDR. When addPrevious is on, the
// same hit also adds the previous pass of this frame: albedo times the
// diffuse weight times that irradiance. No temporal history and no noise.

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
const float kIndirectThickness = 0.05;
const float kIndirectPi = 3.14159265;
const vec2 kIndirectRaysDir[4] = vec2[](
    vec2(0.35, 0.35), vec2(-0.35, 0.35), vec2(0.35, -0.35), vec2(-0.35, -0.35));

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

    vec3 sum = vec3(0.0);
    for (int ray = 0; ray < kIndirectRays; ++ray)
    {
        vec3 dir = normalize(T * kIndirectRaysDir[ray].x + B * kIndirectRaysDir[ray].y + N);
        vec3 origin = worldPos + dir * 0.05;
        vec4 startClip = viewProj * vec4(origin, 1.0);
        vec4 endClip = viewProj * vec4(worldPos + dir * span, 1.0);
        if (startClip.w <= 0.0)
        {
            continue;
        }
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
            float sceneDepth = textureLod(uDepth, sampleUvd.xy, 0.0).r;
            if (sceneDepth <= 0.0001)
            {
                continue;
            }
            float gap = sceneDepth - sampleUvd.z;
            if (gap < 0.0 || gap > kIndirectThickness)
            {
                continue;
            }
            vec3 hitN = unpackNormal(textureLod(uNormal, sampleUvd.xy, 0.0));
            if (dot(hitN, -dir) <= 0.0)
            {
                continue;
            }
            float confidence = 1.0 - gap / kIndirectThickness;
            float facing = max(dot(N, dir), 0.0);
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
            sum += radiance * facing * confidence;
            break;
        }
    }
    return sum * (1.0 / float(kIndirectRays)) * (1.0 / kIndirectPi);
}
