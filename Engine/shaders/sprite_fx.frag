#version 330 core

#include "gt_tonemap.glsl"
#include "sprite_fx.glsl"

in vec2 vTexCoord;
in vec4 vColor;

uniform sampler2D uAlbedo;
uniform vec4 uFxColor;
uniform vec4 uFx0;
uniform vec4 uFx1;
uniform vec4 uFx2;
uniform float uTime;
uniform float uFxMultiply;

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
    vec4 albedo = spriteFxApply(uAlbedo, vTexCoord, vColor, uFxColor, uFx0, uFx1, uFx2, uTime);
    if (uFxMultiply > 0.5)
    {
        vec3 factor = mix(vec3(1.0), clamp(albedo.rgb, 0.0, 1.0), clamp(albedo.a, 0.0, 1.0));
        fragColor = vec4(factor, 1.0);
        return;
    }
    vec3 rgb = gtTonemapInverse(max(albedo.rgb, vec3(0.0)));
    float alpha = clamp(albedo.a, 0.0, 1.0);
    fragColor = vec4(rgb * alpha, alpha);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
