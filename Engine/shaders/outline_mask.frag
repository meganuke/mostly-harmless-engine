#version 330 core
// Flat color on the pixels this mesh owns. Dissolve and LOD discard the same pixels as the camera pass.
#include "lod_dither.glsl"
#include "dissolve.glsl"

in vec3 vObjectPos;

uniform vec4 uColor;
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
    fragColor = vec4(uColor.rgb, 1.0);
}
