#version 450
#extension GL_GOOGLE_include_directive : require
// Heat haze for WebGPU, as particle_distortion.frag: binding 2 of the texture group is a
// copy of the lit picture taken before the transparent pass (transparentPass). Texture RG
// is centred at 0.5, alpha times the particle alpha is the mask, and a full -1..1
// deflection moves the sample by 4 % of the screen; +R right, +G up. gl_FragCoord and the
// copy are both top-left here, so +G takes from V. The scene sample is already HDR and
// fogged, so no fog is added. Premultiplied: the alpha pipeline blends it, the additive
// one adds it.

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 2) in vec3 vFogPos;
layout(location = 0) out vec4 fragColor;

#include "transparent_block.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
layout(set = 1, binding = 2) uniform sampler2D uScene;

void main()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    float mask = clamp(texel.a * vColor.a, 0.0, 1.0);
    vec2 offset = (texel.rg * 2.0 - 1.0) * mask * 0.04;
    vec2 uv = gl_FragCoord.xy * u.invResolution + vec2(offset.x, -offset.y);
    uv = clamp(uv, vec2(0.0), vec2(1.0));
    vec3 warped = texture(uScene, uv).rgb;
    fragColor = vec4(warped * vColor.rgb * mask, mask);
}
