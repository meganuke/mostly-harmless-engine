#version 450
#extension GL_GOOGLE_include_directive : require

// UI fragment (post-tonemap).
// Premultiplied out (rgb*a, a) + pipeline Blend One / OneMinusSrcAlpha.
// Not particle inverse-Reinhard.
// Color effects run on the sampled texel, in screen color, before the widget tint.
// Vertex owns bytes 0..80 (mvp + color). This block starts at byte 80.

#include "ui_fx.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

layout(set = 0, binding = 0) uniform sampler2D uAlbedo;

layout(push_constant) uniform UiFxPush
{
    layout(offset = 80) float time;
    layout(offset = 96) vec4 fxColor;
    layout(offset = 112) vec4 fx0;
    layout(offset = 128) vec4 fx1;
    layout(offset = 144) vec4 fx2;
} uFx;

void main()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    texel = uiFxApply(texel, uFx.fxColor, uFx.fx0, uFx.fx1, uFx.fx2, uFx.time);
    float alpha = texel.a * vColor.a;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}
