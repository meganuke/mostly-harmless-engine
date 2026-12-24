#version 330 core
// The ink line of the Soft toon style: the albedo of the surface under it, darkened, so
// the line on skin is brown and the line on blue cloth is dark blue. No light reaches it.
#include "dissolve.glsl"

in vec2 vTexCoord;
in vec3 vObjectPos;
in vec3 vTint;

uniform sampler2D uAlbedo;
// rgb: the ink colour times the material's tint. a: the width of the line, for the vertex stage.
uniform vec4 uColor;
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
    fragColor = vec4(texture(uAlbedo, vTexCoord).rgb * uColor.rgb * vTint, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
