#version 330 core
#include "lod_dither.glsl"
#include "dissolve.glsl"

in vec2 vTexCoord;
in vec3 vObjectPos;

uniform sampler2D uAlbedo;
uniform float uLodFade;
uniform float uLodInvert;
uniform float uDissolve;
uniform float uDissolveStyle;
uniform float uSweepMinY;
uniform float uSweepHeight;
uniform float uAlphaCutoff;
// A masked face (FaceShade.h), drawn twice: with its faceShade, the parts where faceShade
// times the mask's red stays under 0.5 (an ear), as any caster; with minus it, only the
// face, which the caller draws pushed back along the light (kFaceShadowPush), so the face
// does not shade itself and its chin still shades the neck. 0 for any other caster.
uniform sampler2D uFaceMask;
uniform float uFaceShade;

void main()
{
    lodDither(uLodFade, uLodInvert);
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    if (texture(uAlbedo, vTexCoord).a < uAlphaCutoff)
    {
        discard;
    }
    if (uFaceShade != 0.0)
    {
        bool face = texture(uFaceMask, vTexCoord).r * abs(uFaceShade) >= 0.5;
        if (face == (uFaceShade > 0.0))
        {
            discard;
        }
    }
}
