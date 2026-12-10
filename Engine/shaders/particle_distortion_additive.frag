#version 330 core

// Same refraction as particle_distortion. The pipeline adds this color
// (ONE, ONE) instead of alpha-blending it. A white, fully masked particle
// adds the warped scene on top of the lit image.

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
