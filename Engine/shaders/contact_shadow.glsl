// Short ray toward the light on the resolved depth. The parent declares
// uDepth, uNormal, and uContactSrc (not with MH_CONTACT_VISIBILITY_ONLY), and includes
// normal_pack.glsl and world_from_depth.glsl first. Six steps over 0.25 m. The result
// multiplies the directional mask the parent already sampled.

const float kContactReach = 0.25;

bool mhContactSky(float depth)
{
    return depth <= 0.0001;
}

vec3 mhContactWorld(vec2 uv, float depth, mat4 invViewProj, int vulkanClip)
{
    if (vulkanClip != 0)
    {
        return mhWorldFromDepthVk(uv, depth, invViewProj);
    }
    return mhWorldFromDepthGl(uv, depth, invViewProj);
}

bool mhContactProject(vec3 world, mat4 viewProj, int vulkanClip, out vec2 uv)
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

// How much of the light the short ray lets through, 0 or 1; 1 for the sky and with no light
// direction. WebGPU (contact_shadow_view.frag) takes it alone: its lighting multiplies the
// cascades by it there.
float mhContactVisibility(vec2 uv, float depth, mat4 invViewProj, vec3 towardLight, int vulkanClip)
{
    if (mhContactSky(depth) || dot(towardLight, towardLight) < 0.0001)
    {
        return 1.0;
    }
    vec3 pos = mhContactWorld(uv, depth, invViewProj, vulkanClip);
    vec3 N = unpackNormal(textureLod(uNormal, uv, 0.0));
    vec3 L = normalize(towardLight);
    mat4 viewProj = inverse(invViewProj);
    float vis = 1.0;
    for (int step = 1; step <= 6; ++step)
    {
        float travel = kContactReach * float(step) / 6.0;
        vec3 samplePos = pos + L * travel + N * 0.02;
        vec2 sampleUv;
        if (!mhContactProject(samplePos, viewProj, vulkanClip, sampleUv))
        {
            continue;
        }
        float sampleDepth = textureLod(uDepth, sampleUv, 0.0).r;
        if (mhContactSky(sampleDepth))
        {
            continue;
        }
        vec3 hit = mhContactWorld(sampleUv, sampleDepth, invViewProj, vulkanClip);
        float along = dot(hit - pos, L);
        if (along > 0.008 && along < travel)
        {
            vis = 0.0;
            break;
        }
    }
    return vis;
}

#ifndef MH_CONTACT_VISIBILITY_ONLY
// The directional mask the parent drew (uContactSrc), times the visibility.
float mhContactShadow(vec2 uv, float depth, mat4 invViewProj, vec3 towardLight, int vulkanClip)
{
    float mask = textureLod(uContactSrc, uv, 0.0).r;
    return mask * mhContactVisibility(uv, depth, invViewProj, towardLight, vulkanClip);
}
#endif
