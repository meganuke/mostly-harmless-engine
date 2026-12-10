#version 330 core

// Same refraction as particle_distortion. uScene is the half-resolution color.
// A full -1..1 deflection still shifts by 4% of this half-res target.

in vec2 vTexCoord;
in vec4 vColor;

uniform sampler2D uAlbedo;
uniform sampler2D uScene;
uniform sampler2D uMinMax;
uniform vec2 uInvResolution;
#include "half_coverage.glsl"

out vec4 fragColor;

void main()
{
    float cover = halfCoverage();
    vec4 texel = texture(uAlbedo, vTexCoord);
    float mask = clamp(texel.a * vColor.a, 0.0, 1.0) * cover;
    vec2 offset = (texel.rg * 2.0 - 1.0) * mask * 0.04;
    vec2 uv = clamp(gl_FragCoord.xy * uInvResolution + offset, vec2(0.0), vec2(1.0));
    vec3 warped = texture(uScene, uv).rgb;
    fragColor = vec4(warped * vColor.rgb * mask, mask);
}
