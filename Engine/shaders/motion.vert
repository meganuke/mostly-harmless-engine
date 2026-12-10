#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"

// The palette this instance had a frame ago (binding 3): the same block as this frame's
// when the pose did not change, and no bones for a mesh without a skeleton.
layout(std140) uniform SkinBonesPrev
{
    int uPrevSkinCount;
    int uPrevSkinPad0;
    int uPrevSkinPad1;
    int uPrevSkinPad2;
    mat4 uPrevBones[128];
};

uniform mat4 uMVP;
// The same position, to the last bit, in every program that draws this mesh: the base pass,
// the motion vectors and the outline mask test their depth for equality against another's.
invariant gl_Position;
uniform mat4 uPrevMVP;

// Screen-linear xy and w, divided in the fragment.
noperspective out vec3 vPrev;

#include "motion_prev_skin.glsl"

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    mhApplySkin(position, normal, tangent);
    vec4 prevClip = uPrevMVP * vec4(mhPrevSkinPosition(aPosition), 1.0);
    vPrev = vec3(prevClip.xy, prevClip.w);
    gl_Position = uMVP * vec4(position, 1.0);
}
