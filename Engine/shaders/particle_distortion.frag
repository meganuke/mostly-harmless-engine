#version 330 core

// Heat haze. uScene is a copy of the HDR target taken before this pass.
// Texture RG is centered at 0.5. Alpha times the particle alpha is the mask.
// A full -1..1 deflection shifts the sample by 4% of the screen.
// +R shifts right, +G shifts up. The scene sample is already HDR.
// Premultiplied output. This stem alpha-blends; the additive stem adds it.

in vec2 vTexCoord;
in vec4 vColor;

uniform sampler2D uAlbedo;
uniform sampler2D uScene;
uniform vec2 uInvResolution;

out vec4 fragColor;

void main()
{
    vec4 texel = texture(uAlbedo, vTexCoord);
    float mask = clamp(texel.a * vColor.a, 0.0, 1.0);
    vec2 offset = (texel.rg * 2.0 - 1.0) * mask * 0.04;
    vec2 uv = clamp(gl_FragCoord.xy * uInvResolution + offset, vec2(0.0), vec2(1.0));
    vec3 warped = texture(uScene, uv).rgb;
    fragColor = vec4(warped * vColor.rgb * mask, mask);
}
