#version 330 core

#include "gt_tonemap.glsl"
#include "dissolve.glsl"
#include "water_surface.glsl"

in vec3 vNormal;
in vec3 vWorldPos;
in vec3 vObjectPos;

uniform sampler2D uScene;
uniform vec4 uColor;
uniform vec3 uCamera;
uniform vec2 uInvResolution;
uniform float uTime;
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
#include "fog.glsl"

void mhForwardMain()
{
    mhDissolveClip(vObjectPos, uDissolve, uDissolveStyle, uSweepMinY, uSweepHeight);
    vec2 fragUv = gl_FragCoord.xy * uInvResolution;
    vec2 uv = mhWaterUv(vObjectPos, fragUv, uTime, 1.0);
    vec3 sceneColor = texture(uScene, uv).rgb;
    vec3 rgb = mhWaterColor(vNormal, vWorldPos, vObjectPos, uColor.rgb, uCamera, sceneColor, uTime);
    fragColor = vec4(rgb, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vWorldPos, MH_FOG_BLEND);
}
