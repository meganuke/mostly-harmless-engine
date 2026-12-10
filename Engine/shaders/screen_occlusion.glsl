// Screen-space ambient occlusion and cavity. The parent declares uDepth and
// uNormal, and includes normal_pack.glsl and world_from_depth.glsl first.
// mode 0 leaves the ambient factor at 1. 1 is SSAO, 2 is HBAO, 3 is GTAO.
// GTAO writes an encoded bent normal. The other modes write 0.
// Radius is 0.35 m. Cavity is a 2-pixel normal contrast at strength 0.65.

const float kAoRadius = 0.35;
const float kCavityStrength = 0.65;

const vec3 kAoKernel[8] = vec3[](
    vec3(0.22, 0.08, 0.55),
    vec3(-0.18, 0.16, 0.42),
    vec3(0.10, -0.24, 0.70),
    vec3(-0.28, -0.06, 0.30),
    vec3(0.34, 0.20, 0.85),
    vec3(-0.08, 0.32, 0.25),
    vec3(0.16, -0.12, 0.95),
    vec3(-0.30, 0.22, 0.62));

bool mhSkyDepth(float depth)
{
    return depth <= 0.0001;
}

float mhOcclusionHash(vec2 uv)
{
    return fract(sin(dot(uv, vec2(127.1, 311.7))) * 43758.5453);
}

vec3 mhOcclusionWorld(vec2 uv, float depth, mat4 invViewProj, int vulkanClip)
{
    if (vulkanClip != 0)
    {
        return mhWorldFromDepthVk(uv, depth, invViewProj);
    }
    return mhWorldFromDepthGl(uv, depth, invViewProj);
}

bool mhOcclusionProject(vec3 world, mat4 viewProj, int vulkanClip, out vec2 uv)
{
    vec4 clip = viewProj * vec4(world, 1.0);
    if (clip.w <= 0.05)
    {
        uv = vec2(0.0);
        return false;
    }
    vec3 ndc = clip.xyz / clip.w;
    if (vulkanClip != 0)
    {
        uv = vec2(ndc.x * 0.5 + 0.5, (1.0 - ndc.y) * 0.5);
    }
    else
    {
        uv = ndc.xy * 0.5 + 0.5;
    }
    return uv.x >= 0.0 && uv.x <= 1.0 && uv.y >= 0.0 && uv.y <= 1.0;
}

void mhOcclusionBasis(vec3 N, out vec3 tangent, out vec3 bitangent)
{
    vec3 up = abs(N.y) < 0.999 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    tangent = normalize(cross(up, N));
    bitangent = cross(N, tangent);
}

bool mhOcclusionSample(
    vec2 uv,
    vec3 pos,
    vec3 samplePos,
    mat4 viewProj,
    mat4 invViewProj,
    int vulkanClip,
    out vec3 hit,
    out float dist)
{
    hit = pos;
    dist = 0.0;
    vec2 sampleUv;
    if (!mhOcclusionProject(samplePos, viewProj, vulkanClip, sampleUv))
    {
        return false;
    }
    float sampleDepth = textureLod(uDepth, sampleUv, 0.0).r;
    if (mhSkyDepth(sampleDepth))
    {
        return false;
    }
    hit = mhOcclusionWorld(sampleUv, sampleDepth, invViewProj, vulkanClip);
    dist = length(hit - pos);
    return dist > 0.0001 && dist < kAoRadius;
}

float mhSsao(vec2 uv, vec3 pos, vec3 N, vec3 tangent, vec3 bitangent, mat4 viewProj, mat4 invViewProj, int vulkanClip)
{
    float angle = mhOcclusionHash(uv) * 6.2831853;
    float cs = cos(angle);
    float sn = sin(angle);
    float ao = 0.0;
    for (int i = 0; i < 8; ++i)
    {
        vec3 k = kAoKernel[i];
        vec3 turned = vec3(k.x * cs - k.y * sn, k.x * sn + k.y * cs, k.z);
        float scale = mix(0.25, 1.0, float(i) / 7.0);
        vec3 samplePos = pos + normalize(tangent * turned.x + bitangent * turned.y + N * turned.z) * (kAoRadius * scale);
        vec3 hit;
        float dist;
        if (!mhOcclusionSample(uv, pos, samplePos, viewProj, invViewProj, vulkanClip, hit, dist))
        {
            continue;
        }
        float range = 1.0 - smoothstep(kAoRadius * 0.4, kAoRadius, dist);
        if (dot(hit - pos, N) < -0.015)
        {
            ao += range;
        }
    }
    return clamp(1.0 - ao / 8.0, 0.0, 1.0);
}

float mhHbao(vec2 uv, vec3 pos, vec3 N, vec3 tangent, vec3 bitangent, mat4 viewProj, mat4 invViewProj, int vulkanClip)
{
    float angle = mhOcclusionHash(uv) * 6.2831853;
    float ao = 0.0;
    for (int dir = 0; dir < 4; ++dir)
    {
        float slice = angle + float(dir) * 1.5707963;
        vec3 side = tangent * cos(slice) + bitangent * sin(slice);
        float horizon = -1.0;
        for (int step = 1; step <= 4; ++step)
        {
            vec3 samplePos = pos + side * (kAoRadius * float(step) / 4.0) + N * 0.02;
            vec3 hit;
            float dist;
            if (!mhOcclusionSample(uv, pos, samplePos, viewProj, invViewProj, vulkanClip, hit, dist))
            {
                continue;
            }
            horizon = max(horizon, dot(normalize(hit - pos), N));
        }
        ao += clamp(horizon, 0.0, 1.0);
    }
    return clamp(1.0 - ao / 4.0, 0.0, 1.0);
}

float mhGtao(
    vec2 uv,
    vec3 pos,
    vec3 N,
    vec3 tangent,
    vec3 bitangent,
    mat4 viewProj,
    mat4 invViewProj,
    int vulkanClip,
    out vec3 bentEncoded)
{
    float angle = mhOcclusionHash(uv) * 6.2831853;
    vec3 bent = N;
    float ao = 0.0;
    for (int slice = 0; slice < 2; ++slice)
    {
        float sliceAngle = angle + float(slice) * 1.5707963;
        vec3 side = tangent * cos(sliceAngle) + bitangent * sin(sliceAngle);
        float positive = -1.0;
        float negative = -1.0;
        for (int step = 1; step <= 4; ++step)
        {
            float reach = kAoRadius * float(step) / 4.0;
            vec3 hit;
            float dist;
            if (mhOcclusionSample(uv, pos, pos + side * reach + N * 0.02, viewProj, invViewProj, vulkanClip, hit, dist))
            {
                positive = max(positive, dot(normalize(hit - pos), N));
            }
            if (mhOcclusionSample(uv, pos, pos - side * reach + N * 0.02, viewProj, invViewProj, vulkanClip, hit, dist))
            {
                negative = max(negative, dot(normalize(hit - pos), N));
            }
        }
        float high = clamp(positive, 0.0, 1.0);
        float low = clamp(negative, 0.0, 1.0);
        ao += (high + low) * 0.5;
        bent += side * (low - high);
        bent += N * (1.0 - max(high, low));
    }
    if (dot(bent, bent) < 0.0001)
    {
        bent = N;
    }
    bentEncoded = normalize(bent) * 0.5 + 0.5;
    return clamp(1.0 - ao / 2.0, 0.0, 1.0);
}

float mhCavity(vec2 uv, vec3 N)
{
    vec2 texel = 2.0 / vec2(textureSize(uNormal, 0));
    vec2 taps[4] = vec2[](vec2(1.0, 0.0), vec2(-1.0, 0.0), vec2(0.0, 1.0), vec2(0.0, -1.0));
    float edge = 0.0;
    for (int i = 0; i < 4; ++i)
    {
        vec3 neighbor = unpackNormal(textureLod(uNormal, uv + taps[i] * texel, 0.0));
        edge += clamp(1.0 - dot(N, neighbor), 0.0, 1.0);
    }
    return 1.0 - (edge * 0.25) * kCavityStrength;
}

void mhScreenOcclusion(
    vec2 uv,
    float depth,
    mat4 invViewProj,
    int mode,
    int cavityOn,
    int vulkanClip,
    out float occlusion,
    out vec3 bentEncoded)
{
    bentEncoded = vec3(0.0);
    occlusion = 1.0;
    vec3 N = unpackNormal(textureLod(uNormal, uv, 0.0));
    if (mode > 0)
    {
        vec3 pos = mhOcclusionWorld(uv, depth, invViewProj, vulkanClip);
        vec3 tangent;
        vec3 bitangent;
        mhOcclusionBasis(N, tangent, bitangent);
        mat4 viewProj = inverse(invViewProj);
        if (mode == 2)
        {
            occlusion = mhHbao(uv, pos, N, tangent, bitangent, viewProj, invViewProj, vulkanClip);
        }
        else if (mode == 3)
        {
            occlusion = mhGtao(uv, pos, N, tangent, bitangent, viewProj, invViewProj, vulkanClip, bentEncoded);
        }
        else
        {
            occlusion = mhSsao(uv, pos, N, tangent, bitangent, viewProj, invViewProj, vulkanClip);
        }
    }
    if (cavityOn != 0)
    {
        occlusion *= mhCavity(uv, N);
    }
    occlusion = clamp(occlusion, 0.0, 1.0);
}
