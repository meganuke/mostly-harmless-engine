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

void main()
{
    lodDither(uLodFade, uLodInvert);
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    // Directional and spot. No gl_FragDepth write: polygon offset is the depth
    // that lands in the map. Point lights are shadow_point.frag. Sharing one
    // shader makes this path's depth undefined wherever the point path writes.
}
