#version 450
#extension GL_EXT_samplerless_texture_functions : require
// WebGPU's half copy of the lit picture for the half-size heat haze (halfResPass), as
// half_scene.frag: the average of the 2x2 lit pixels under each half pixel. Both run their rows
// the same way.

layout(set = 0, binding = 0) uniform texture2D uHdr;
layout(location = 0) out vec4 fragColor;

void main()
{
    ivec2 size = textureSize(uHdr, 0);
    ivec2 origin = ivec2(gl_FragCoord.xy) * 2;
    ivec2 limit = max(size - ivec2(1), ivec2(0));
    vec3 c00 = texelFetch(uHdr, clamp(origin, ivec2(0), limit), 0).rgb;
    vec3 c10 = texelFetch(uHdr, clamp(origin + ivec2(1, 0), ivec2(0), limit), 0).rgb;
    vec3 c01 = texelFetch(uHdr, clamp(origin + ivec2(0, 1), ivec2(0), limit), 0).rgb;
    vec3 c11 = texelFetch(uHdr, clamp(origin + ivec2(1, 1), ivec2(0), limit), 0).rgb;
    fragColor = vec4((c00 + c10 + c01 + c11) * 0.25, 1.0);
}
