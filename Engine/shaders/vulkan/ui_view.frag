#version 450
#extension GL_GOOGLE_include_directive : require

// UI fragment after tonemap. Premultiplied (rgb*a, a).
// Color effects run on the sampled texel, in screen color, before the tint.

#include "ui_fx.glsl"
#include "ui_block.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

void main()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    texel = uiFxApply(texel, u.fxColor, u.fx0, u.fx1, u.fx2, u.time);
    float alpha = texel.a * vColor.a;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}
