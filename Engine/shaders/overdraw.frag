#version 330 core

#include "lod_dither.glsl"
#include "dissolve.glsl"

in vec3 vObjectPos;

uniform float uLodFade;
uniform float uLodInvert;
uniform float uDissolve;
uniform float uDissolveStyle;
uniform float uSweepMinY;
uniform float uSweepHeight;

out vec4 fragColor;

void main()
{
    lodDither(uLodFade, uLodInvert);
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    fragColor = vec4(1.0, 0.0, 0.0, 1.0);
}
