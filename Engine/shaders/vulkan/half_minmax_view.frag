#version 450
#extension GL_EXT_samplerless_texture_functions : require
// WebGPU's half-size depth range (halfResPass), as half_minmax.frag: red the farther and green
// the nearer of the 2x2 scene depths under each half pixel, reverse-Z. It reads the G-buffer's
// Depth32Float itself, without a sampler, so the particles' coverage compares full depths. The
// half target runs its rows as the lit picture does and the G-buffer the other way: half row r
// covers the lit picture's rows 2r and 2r + 1, which are G-buffer rows H - 1 - 2r and H - 2 - 2r.

layout(set = 0, binding = 0) uniform texture2D uDepth;
layout(location = 0) out vec4 fragColor;

void main()
{
    ivec2 size = textureSize(uDepth, 0);
    ivec2 limit = max(size - ivec2(1), ivec2(0));
    ivec2 lit = ivec2(gl_FragCoord.xy) * 2;
    ivec2 origin = ivec2(lit.x, size.y - 1 - lit.y);
    float d00 = texelFetch(uDepth, clamp(origin, ivec2(0), limit), 0).r;
    float d10 = texelFetch(uDepth, clamp(origin + ivec2(1, 0), ivec2(0), limit), 0).r;
    float d01 = texelFetch(uDepth, clamp(origin - ivec2(0, 1), ivec2(0), limit), 0).r;
    float d11 = texelFetch(uDepth, clamp(origin + ivec2(1, -1), ivec2(0), limit), 0).r;
    float dMin = min(min(d00, d10), min(d01, d11));
    float dMax = max(max(d00, d10), max(d01, d11));
    fragColor = vec4(dMin, dMax, 0.0, 1.0);
}
