// Diffuse-only scatter. Four taps, eight pixels. HDR alpha is the diffuse
// luminance from the Disney light pass. Specular and the sky fallback stay
// in RGB. The stencil test, outside this shader, limits the write to skin.

// Where the lit picture is read for a depth uv. WebGPU's lit picture runs its rows the
// other way from its G-buffer and defines this before the include.
#ifndef MH_LIT_UV
#define MH_LIT_UV(uv) (uv)
#endif

const float kScatter = 0.65;
const float kSkinDepthGate = 0.02;

float skinLuminance(vec3 color)
{
    return dot(color, vec3(0.2126, 0.7152, 0.0722));
}

vec3 skinDiffuse(vec4 sampleLit)
{
    float share = clamp(sampleLit.a / max(skinLuminance(sampleLit.rgb), 0.0001), 0.0, 1.0);
    return sampleLit.rgb * share;
}

vec3 skinScatter(vec2 uv)
{
    float depth = textureLod(uDepth, uv, 0.0).r;
    if (depth <= 0.0001)
    {
        return vec3(0.0);
    }

    vec3 centerDiffuse = skinDiffuse(textureLod(uLit, MH_LIT_UV(uv), 0.0));
    vec2 texel = 1.0 / vec2(textureSize(uDepth, 0));
    vec2 offsets[4] = vec2[](
        vec2(8.0, 0.0), vec2(-8.0, 0.0), vec2(0.0, 8.0), vec2(0.0, -8.0));
    vec3 sum = centerDiffuse;
    float weight = 1.0;
    for (int i = 0; i < 4; ++i)
    {
        vec2 sampleUv = clamp(uv + offsets[i] * texel, vec2(0.001), vec2(0.999));
        float sampleDepth = textureLod(uDepth, sampleUv, 0.0).r;
        if (sampleDepth <= 0.0001)
        {
            continue;
        }
        float gap = abs(sampleDepth - depth);
        if (gap > kSkinDepthGate)
        {
            continue;
        }
        float w = 1.0 - gap / kSkinDepthGate;
        sum += skinDiffuse(textureLod(uLit, MH_LIT_UV(sampleUv), 0.0)) * w;
        weight += w;
    }
    vec3 blurred = sum / weight;
    return mix(centerDiffuse, blurred, kScatter) - centerDiffuse;
}
