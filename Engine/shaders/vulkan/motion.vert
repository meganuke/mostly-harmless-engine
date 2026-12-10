#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;

// The palette this instance had a frame ago: the skin set again as set 1, at another
// offset. The same block as this frame's when the pose did not change, and no bones for a
// mesh without a skeleton.
layout(std140, set = 1, binding = 0) uniform SkinBonesPrev
{
    int uPrevSkinCount;
    int uPrevSkinPad0;
    int uPrevSkinPad1;
    int uPrevSkinPad2;
    mat4 uPrevBones[128];
};

// Screen-linear xy and w, divided in the fragment.
layout(location = 0) noperspective out vec3 vPrev;

layout(push_constant) uniform MotionPush
{
    mat4 mvp;
    mat4 prevMvp;
} u;

// This pass draws the mesh over the depth its base pass wrote, and tests against it.
// The base pass is invariant (instance.inc.glsl), which also turns off the fused
// multiply-add a compiler may otherwise use. Without the same qualifier here the two
// positions differ in the last bit and the test fails on scattered pixels.
invariant gl_Position;

#include "motion_prev_skin.glsl"

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    mhApplySkin(position, normal, tangent);
    vec4 prevClip = u.prevMvp * vec4(mhPrevSkinPosition(aPosition), 1.0);
    vPrev = vec3(prevClip.xy, prevClip.w);
    gl_Position = u.mvp * vec4(position, 1.0);
}
