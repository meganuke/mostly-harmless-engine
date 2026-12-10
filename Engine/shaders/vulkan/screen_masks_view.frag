#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's screen masks, one pass for both (screenMasksPass): red the ambient occlusion and
// cavity (screen_occlusion.glsl, as screen_occlusion.frag), green the contact shadow of the
// sun with the cascades (contact_shadow.glsl's visibility, as contact_shadow.frag). The
// lighting passes read them at their own pixel (scene_light_frame.glsl, mhScreenMasks):
// the ambient times red, the sun's cascades times green. 1 where a mask is off. The second
// target is the bent normal GTAO finds, encoded, 0 under the other modes, as the desktop's
// occlusion pass writes it: Disney's indirect light turns its rays to it (indirect_gi.glsl).
#include "normal_pack.glsl"
#include "world_from_depth.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragMasks;
layout(location = 1) out vec4 fragBent;

layout(std140, set = 0, binding = 0) uniform MaskBlock
{
    // The inverse of the vulkanClip view-projection, as the lighting passes have it.
    mat4 invViewProj;
    // x: the occlusion mode (0 off, 1 SSAO, 2 HBAO, 3 GTAO), y: cavity on.
    ivec4 params;
    // xyz: toward the sun, w: 1 when the contact shadow is on.
    vec4 towardLight;
} u;

layout(set = 0, binding = 1) uniform sampler2D uNormal;
layout(set = 0, binding = 2) uniform sampler2D uDepth;

#include "screen_occlusion.glsl"
#define MH_CONTACT_VISIBILITY_ONLY 1
#include "contact_shadow.glsl"

void main()
{
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(uDepth, gUv, 0.0).r;
    float occlusion = 1.0;
    float contact = 1.0;
    vec3 bent = vec3(0.0);
    if (!mhSkyDepth(depth))
    {
        if (u.params.x != 0 || u.params.y != 0)
        {
            mhScreenOcclusion(gUv, depth, u.invViewProj, u.params.x, u.params.y, 1, occlusion, bent);
        }
        if (u.towardLight.w > 0.5)
        {
            contact = mhContactVisibility(gUv, depth, u.invViewProj, u.towardLight.xyz, 1);
        }
    }
    fragMasks = vec4(occlusion, contact, 0.0, 1.0);
    fragBent = vec4(bent, 0.0);
}
