#version 330 core

// UI fragment (post-tonemap).
// The shader outputs premultiplied RGB (rgb*a) and the draw uses
// Blend One OneMinusSrcAlpha.
// Do NOT apply particle inverse-Reinhard here — particles are HDR pre-tonemap; UI is LDR after.
// Color effects run on the sampled texel, in screen color, before the widget tint.

#include "ui_fx.glsl"

in vec2 vTexCoord;
in vec4 vColor;

uniform sampler2D uAlbedo;
uniform float uTime;
uniform vec4 uFxColor;
uniform vec4 uFx0;
uniform vec4 uFx1;
uniform vec4 uFx2;

out vec4 fragColor;

void main()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    texel = uiFxApply(texel, uFxColor, uFx0, uFx1, uFx2, uTime);
    float alpha = texel.a * vColor.a;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}
