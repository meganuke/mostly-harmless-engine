#version 450
#extension GL_GOOGLE_include_directive : require

// Same Unity multiply as the GL particle shader. This pass is still in the
// HDR buffer, so map the authored color through the inverse of the GT
// tonemap. A fully covered particle then comes back out as the authored color.

#include "gt_tonemap.glsl"
#include "particle_surface.glsl"

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 3) flat in vec3 vFrameStep;
layout(location = 4) flat in vec3 vEdge;
layout(location = 5) flat in float vPacked;
layout(location = 0) out vec4 fragColor;

#include "fog_frame_vulkan.glsl"
layout(location = 2) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
// The second texture (mhParticleSecond). How it is mixed rides in the push block's sprite
// effect ops.
layout(set = 1, binding = 3) uniform sampler2D uSecond;
// Soft particles (mhParticleSoft): the frame's depth, bound only for a draw that asks for
// the fade (VulkanDescriptors::softParticleSet), and the fade distance, which rides in the
// draw's dissolve amount (TransparentPush).
layout(set = 1, binding = 1) uniform sampler2D uSceneDepth;
layout(push_constant) uniform SoftPush
{
    layout(offset = 176) float softDistance;
    layout(offset = 208) vec4 fx0;
    layout(offset = 224) vec4 fx1;
} uSoft;
#include "world_from_depth.glsl"

void mhForwardMain()
{
    // Both frames of the sheet are read before anything that may discard. The next
    // one only when the card is between two, with the first one's derivatives.
    vec2 texDx = dFdx(vTexCoord);
    vec2 texDy = dFdy(vTexCoord);
    // The second texture first: it may push the first one's coordinate.
    vec4 second = vec4(1.0);
    if (uSoft.fx0.x > 0.5)
    {
        second = textureGrad(uSecond, mhParticleSecondUv(vTexCoord, uSoft.fx1), texDx * uSoft.fx1.xy, texDy * uSoft.fx1.xy);
    }
    vec2 cardUv = vTexCoord + mhParticleDistort(second, uSoft.fx0);
    vec4 texel = textureGrad(uAlbedo, cardUv, texDx, texDy);
    vec4 nextTexel = texel;
    if (mhParticleFrameBlend(vFrameStep, vPacked) > 0.0)
    {
        nextTexel = textureGrad(uAlbedo, cardUv + vFrameStep.xy, texDx, texDy);
    }
    texel = mhParticleSecond(texel, second, uSoft.fx0);
    nextTexel = mhParticleSecond(nextTexel, second, uSoft.fx0);
    float soft = 1.0;
    if (uSoft.softDistance > 0.0)
    {
        float sceneDepth = texelFetch(uSceneDepth, ivec2(gl_FragCoord.xy), 0).r;
        vec2 screenUv = gl_FragCoord.xy / vec2(textureSize(uSceneDepth, 0));
        soft = mhParticleSoft(
            uSoft.softDistance, sceneDepth, mhWorldFromDepthVk(screenUv, sceneDepth, uFrame.invViewProj), vFogPos);
    }
    fragColor = mhParticleSurface(texel, nextTexel, vColor, vFrameStep, vEdge, vPacked) * soft;
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
