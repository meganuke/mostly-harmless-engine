#version 330 core
#include "lod_dither.glsl"
#include "dissolve.glsl"

in vec3 vWorldPos;
in vec3 vObjectPos;
uniform vec3 uLightPos;
uniform float uFar;
uniform float uLodFade;
uniform float uLodInvert;
uniform float uDissolve;
uniform float uDissolveStyle;
uniform float uSweepMinY;
uniform float uSweepHeight;

void main()
{
    lodDither(uLodFade, uLodInvert);
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    float dist = length(vWorldPos - uLightPos);
    gl_FragDepth = dist / max(uFar, 0.001);
}
