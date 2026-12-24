#version 330 core
#include "dissolve.glsl"

in vec2 vTexCoord;
in vec3 vNormal;
in vec3 vWorldPos;
in vec3 vObjectPos;

uniform sampler2D uAlbedo;
uniform vec4 uColor;
uniform vec3 uCamera;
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
    vec3 toCamera = uCamera - vWorldPos;
    float viewLen2 = dot(toCamera, toCamera);
    vec3 view = viewLen2 > 1.0e-8 ? toCamera * inversesqrt(viewLen2) : vec3(0.0, 0.0, 1.0);
    float facing = clamp(abs(dot(normalize(vNormal), view)), 0.0, 1.0);
    float rim = pow(1.0 - facing, 4.0);
    vec3 albedo = texture(uAlbedo, vTexCoord).rgb;
    float alpha = uColor.a * mix(0.10, 1.0, rim);
    vec3 rgb = mix(albedo, uColor.rgb, rim);
    fragColor = vec4(rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vWorldPos, MH_FOG_BLEND);
}
