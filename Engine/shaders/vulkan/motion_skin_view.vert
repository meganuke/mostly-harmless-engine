#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 1
#include "skinning.inc.glsl"

// WebGPU's motion pass for a skinned mesh (motion.vert on the desktop). It draws over the
// G-buffer's depth with the matrix the G-buffer pass used (screenClip), so it lands on the
// same pixels; the previous position goes through the unflipped Vulkan clip, as
// motionPrevUv expects. The WebGPU compile negates clip Y once.

layout(location = 0) in vec3 inPosition;

layout(set = 0, binding = 0) uniform MotionBlock
{
    mat4 mvp;
    mat4 prevMvp;
} u;

// The palette this instance had a frame ago: this frame's again when the pose did not
// change.
layout(std140, set = 0, binding = 2) uniform SkinBonesPrev
{
    int uPrevSkinCount;
    int uPrevSkinPad0;
    int uPrevSkinPad1;
    int uPrevSkinPad2;
    mat4 uPrevBones[128];
};

// Screen-linear xy and w, divided in the fragment.
layout(location = 0) noperspective out vec3 vPrev;

#include "motion_prev_skin.glsl"

void main()
{
    vec3 position = inPosition;
    vec3 normal = vec3(0.0, 1.0, 0.0);
    vec3 tangent = vec3(1.0, 0.0, 0.0);
    mhApplySkin(position, normal, tangent);
    vec4 prevClip = u.prevMvp * vec4(mhPrevSkinPosition(inPosition), 1.0);
    vPrev = vec3(prevClip.xy, prevClip.w);
    gl_Position = u.mvp * vec4(position, 1.0);
}
