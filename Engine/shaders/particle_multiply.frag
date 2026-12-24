#version 330 core

// Multiply darkens the HDR pixel already behind the particle.
// The fragment is the factor, not a premultiplied color: white is 1 and
// leaves the picture unchanged. Blend is ZERO, SRC_COLOR, and alpha is not written.

in vec2 vTexCoord;
in vec4 vColor;

uniform sampler2D uAlbedo;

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
    vec4 albedo = texture(uAlbedo, vTexCoord) * vColor;
    vec3 factor = mix(vec3(1.0), clamp(albedo.rgb, 0.0, 1.0), clamp(albedo.a, 0.0, 1.0));
    fragColor = vec4(factor, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
