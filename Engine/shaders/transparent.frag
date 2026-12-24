#version 330 core
#include "dissolve.glsl"

in vec2 vTexCoord;
in vec4 vColor;
in vec3 vObjectPos;

uniform sampler2D uAlbedo;
uniform float uDissolve;
uniform float uDissolveStyle;
uniform float uSweepMinY;
uniform float uSweepHeight;

out vec4 fragColor;

// The scene's fog (Fog.h, fog.glsl): the frame's block, and how this draw blends into
// what is behind it (mhFogForward).
uniform vec4 uFog[19];
uniform int uFogBlend;
#define MH_FOG(i) uFog[i]
// The fog's own picture (fog.glsl, mhFogLit).
uniform sampler2D uFogShade;
#define MH_FOG_SHADE_TEXTURE uFogShade
#define MH_FOG_BLEND uFogBlend
in vec3 vFogPos;
#include "fog.glsl"

void mhForwardMain()
{
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    vec4 texel = texture(uAlbedo, vTexCoord);
    float alpha = texel.a * vColor.a;
    fragColor = vec4(texel.rgb * vColor.rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
