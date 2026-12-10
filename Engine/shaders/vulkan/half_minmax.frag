#version 450

layout(origin_upper_left) in vec4 gl_FragCoord;

// Binding 2 is the D32 depth sample on the debug set. That set already uses a
// nearest clamp sampler. OpImageFetch of a D32 depth image device-losts on NVIDIA.
layout(set = 0, binding = 2) uniform sampler2D uDepth;
layout(location = 0) out vec4 fragColor;

float loadDepth(ivec2 texel, ivec2 size)
{
    vec2 uv = (vec2(texel) + vec2(0.5)) / vec2(size);
    return textureLod(uDepth, uv, 0.0).r;
}

void main()
{
    ivec2 size = textureSize(uDepth, 0);
    ivec2 limit = max(size - ivec2(1), ivec2(0));
    ivec2 origin = clamp(ivec2(gl_FragCoord.xy) * 2, ivec2(0), limit);
    float d00 = loadDepth(origin, size);
    float d10 = loadDepth(min(origin + ivec2(1, 0), limit), size);
    float d01 = loadDepth(min(origin + ivec2(0, 1), limit), size);
    float d11 = loadDepth(min(origin + ivec2(1, 1), limit), size);
    float dMin = min(min(d00, d10), min(d01, d11));
    float dMax = max(max(d00, d10), max(d01, d11));
    fragColor = vec4(dMin, dMax, 0.0, 1.0);
}
