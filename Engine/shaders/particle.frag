#version 330 core

// Unity Particles/Standard Unlit (_ALPHABLEND_ON):
// albedo = sample(albedo) * particle color.
// This draws into the HDR buffer with premultiplied blending, so map the
// authored color through the inverse of the GT tonemap. A fully covered
// particle then comes back out as the color that was authored.

#include "gt_tonemap.glsl"
#include "particle_surface.glsl"

in vec2 vTexCoord;
in vec4 vColor;
flat in vec3 vFrameStep;
flat in vec3 vEdge;
flat in float vPacked;

uniform sampler2D uAlbedo;
// The second texture and how it is mixed (mhParticleSecond).
uniform sampler2D uSecond;
uniform vec4 uFx0;
uniform vec4 uFx1;
// Soft particles (mhParticleSoft): the scene's depth, the way back from it to the world,
// and the fade distance, which rides in the draw's dissolve amount.
uniform sampler2D uSceneDepth;
uniform mat4 uInvViewProj;
uniform float uDissolve;
#include "world_from_depth.glsl"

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
    // Both frames of the sheet are read before anything that may discard. The next
    // one only when the card is between two, with the first one's derivatives.
    vec2 texDx = dFdx(vTexCoord);
    vec2 texDy = dFdy(vTexCoord);
    // The second texture first: it may push the first one's coordinate.
    vec4 second = vec4(1.0);
    if (uFx0.x > 0.5)
    {
        second = textureGrad(uSecond, mhParticleSecondUv(vTexCoord, uFx1), texDx * uFx1.xy, texDy * uFx1.xy);
    }
    vec2 cardUv = vTexCoord + mhParticleDistort(second, uFx0);
    vec4 texel = textureGrad(uAlbedo, cardUv, texDx, texDy);
    vec4 nextTexel = texel;
    if (mhParticleFrameBlend(vFrameStep, vPacked) > 0.0)
    {
        nextTexel = textureGrad(uAlbedo, cardUv + vFrameStep.xy, texDx, texDy);
    }
    texel = mhParticleSecond(texel, second, uFx0);
    nextTexel = mhParticleSecond(nextTexel, second, uFx0);
    float soft = 1.0;
    if (uDissolve > 0.0)
    {
        float sceneDepth = texelFetch(uSceneDepth, ivec2(gl_FragCoord.xy), 0).r;
        vec2 screenUv = gl_FragCoord.xy / vec2(textureSize(uSceneDepth, 0));
        soft = mhParticleSoft(uDissolve, sceneDepth, mhWorldFromDepthGl(screenUv, sceneDepth, uInvViewProj), vFogPos);
    }
    fragColor = mhParticleSurface(texel, nextTexel, vColor, vFrameStep, vEdge, vPacked) * soft;
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
