#version 330 core

uniform sampler2D uHdr;

out vec4 fragColor;

void main()
{
    ivec2 size = textureSize(uHdr, 0);
    ivec2 origin = ivec2(gl_FragCoord.xy) * 2;
    ivec2 limit = size - ivec2(1);
    vec3 c00 = texelFetch(uHdr, clamp(origin, ivec2(0), limit), 0).rgb;
    vec3 c10 = texelFetch(uHdr, clamp(origin + ivec2(1, 0), ivec2(0), limit), 0).rgb;
    vec3 c01 = texelFetch(uHdr, clamp(origin + ivec2(0, 1), ivec2(0), limit), 0).rgb;
    vec3 c11 = texelFetch(uHdr, clamp(origin + ivec2(1, 1), ivec2(0), limit), 0).rgb;
    fragColor = vec4((c00 + c10 + c01 + c11) * 0.25, 1.0);
}
