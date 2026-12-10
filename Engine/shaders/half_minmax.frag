#version 330 core

uniform sampler2D uDepth;

out vec4 fragColor;

void main()
{
    ivec2 size = textureSize(uDepth, 0);
    ivec2 origin = ivec2(gl_FragCoord.xy) * 2;
    ivec2 limit = size - ivec2(1);
    float d00 = texelFetch(uDepth, clamp(origin, ivec2(0), limit), 0).r;
    float d10 = texelFetch(uDepth, clamp(origin + ivec2(1, 0), ivec2(0), limit), 0).r;
    float d01 = texelFetch(uDepth, clamp(origin + ivec2(0, 1), ivec2(0), limit), 0).r;
    float d11 = texelFetch(uDepth, clamp(origin + ivec2(1, 1), ivec2(0), limit), 0).r;
    float dMin = min(min(d00, d10), min(d01, d11));
    float dMax = max(max(d00, d10), max(d01, d11));
    fragColor = vec4(dMin, dMax, 0.0, 1.0);
}
