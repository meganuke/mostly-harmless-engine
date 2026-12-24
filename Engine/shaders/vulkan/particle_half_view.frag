#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's particle at half resolution, as particle_half.frag: particle_view.frag faded by how
// far behind the scene's 2x2 depths it is (half_view.glsl). The albedo is sampled before the
// coverage test, which may discard: WGSL wants every sample in uniform control flow.

#include "gt_tonemap.glsl"
#include "particle_surface.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 3) flat in vec3 vFrameStep;
layout(location = 4) flat in vec3 vEdge;
layout(location = 5) flat in float vPacked;
layout(location = 0) out vec4 fragColor;

#include "transparent_block.glsl"
// The sprite vertex shader (sprite_fx_view.vert) writes it.
layout(location = 2) in vec3 vFogPos;
// This pass is drawn at half size, as the fog's own picture is (fog.glsl).
#define MH_FOG_SHADE_SCALE 1.0
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
// The second texture (mhParticleSecond) and its sampler. How it is mixed rides in the
// block's sprite effect ops.
layout(set = 1, binding = 5) uniform sampler2D uSecond;
#include "half_view.glsl"
// Soft particles (mhParticleSoft): the fade distance rides in the block's dissolve amount.
// The depth is the farther one of the half target's range.
#include "world_from_depth.glsl"

void mhForwardMain()
{
    // Both frames of the sheet are read before anything that may discard. The next
    // one only when the card is between two, with the first one's derivatives.
    vec2 texDx = dFdx(vTexCoord);
    vec2 texDy = dFdy(vTexCoord);
    // The second texture first: it may push the first one's coordinate.
    vec4 second = vec4(1.0);
    if (u.fx0.x > 0.5)
    {
        second = textureGrad(uSecond, mhParticleSecondUv(vTexCoord, u.fx1), texDx * u.fx1.xy, texDy * u.fx1.xy);
    }
    vec2 cardUv = vTexCoord + mhParticleDistort(second, u.fx0);
    vec4 texel = textureGrad(uAlbedo, cardUv, texDx, texDy);
    vec4 nextTexel = texel;
    if (mhParticleFrameBlend(vFrameStep, vPacked) > 0.0)
    {
        nextTexel = textureGrad(uAlbedo, cardUv + vFrameStep.xy, texDx, texDy);
    }
    texel = mhParticleSecond(texel, second, u.fx0);
    nextTexel = mhParticleSecond(nextTexel, second, u.fx0);
    float cover = halfCoverage();
    float soft = 1.0;
    if (u.dissolve > 0.0)
    {
        float sceneDepth = texelFetch(uHalfMinMax, ivec2(gl_FragCoord.xy), 0).r;
        // The half target's rows run as the lit picture's, the other way from the G-buffer's
        // the matrix goes back from (half_view.glsl): the row is mirrored for it.
        vec2 screenUv = gl_FragCoord.xy / vec2(textureSize(uHalfMinMax, 0));
        screenUv.y = 1.0 - screenUv.y;
        soft = mhParticleSoft(u.dissolve, sceneDepth, mhWorldFromDepthVk(screenUv, sceneDepth, u.invViewProj), vFogPos);
    }
    fragColor = mhParticleSurface(texel, nextTexel, vColor, vFrameStep, vEdge, vPacked) * (cover * soft);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
