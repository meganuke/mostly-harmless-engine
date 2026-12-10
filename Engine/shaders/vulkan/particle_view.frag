#version 450
#extension GL_GOOGLE_include_directive : require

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
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;
// The second texture (mhParticleSecond) and its sampler. How it is mixed rides in the
// block's sprite effect ops.
layout(set = 1, binding = 3) uniform sampler2D uSecond;
// Soft particles (mhParticleSoft): the G-buffer's depth colour, read by the pixel, so no
// sampler is bound for it. The fade distance rides in the block's dissolve amount.
#extension GL_EXT_samplerless_texture_functions : require
layout(set = 1, binding = 2) uniform texture2D uSceneDepth;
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
    float soft = 1.0;
    if (u.dissolve > 0.0)
    {
        // The transparent pass draws on the lit picture, whose rows run the other way from
        // the G-buffer's (WebGpuRenderSystem: vulkanClip against screenClip): this pixel's
        // depth is in the mirrored row, and that row is the one the matrix goes back from.
        ivec2 depthSize = textureSize(uSceneDepth, 0);
        ivec2 depthPixel = ivec2(int(gl_FragCoord.x), depthSize.y - 1 - int(gl_FragCoord.y));
        float sceneDepth = texelFetch(uSceneDepth, depthPixel, 0).r;
        vec2 screenUv = (vec2(depthPixel) + 0.5) / vec2(depthSize);
        soft = mhParticleSoft(u.dissolve, sceneDepth, mhWorldFromDepthVk(screenUv, sceneDepth, u.invViewProj), vFogPos);
    }
    fragColor = mhParticleSurface(texel, nextTexel, vColor, vFrameStep, vEdge, vPacked) * soft;
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
