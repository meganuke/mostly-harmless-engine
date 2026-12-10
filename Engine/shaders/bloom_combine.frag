#version 330 core

in vec2 vUv;
uniform sampler2D uBloom;
uniform float uStrength;

out vec4 fragColor;

void main()
{
    // Additive contribution: caller blends ONE, ONE onto HDR.
    vec3 bloom = max(texture(uBloom, vUv).rgb, vec3(0.0));
    fragColor = vec4(bloom * uStrength, 1.0);
}
