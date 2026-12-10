#version 330 core

in vec2 vTexCoord;
in vec4 vColor;

uniform sampler2D uAlbedo;
uniform sampler2D uMinMax;
#include "half_coverage.glsl"

out vec4 fragColor;

// The scene's fog (Fog.h, fog.glsl): the frame's block, and how this draw blends into
// what is behind it (mhFogForward).
uniform vec4 uFog[19];
uniform int uFogBlend;
#define MH_FOG(i) uFog[i]
#define MH_FOG_BLEND uFogBlend
in vec3 vFogPos;
#include "fog.glsl"

void mhForwardMain()
{
    float cover = halfCoverage();
    vec4 texel = texture(uAlbedo, vTexCoord);
    float alpha = texel.a * vColor.a * cover;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
