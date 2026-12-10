#version 450
#extension GL_GOOGLE_include_directive : require
// motion_hull_view.vert for a skinned mesh: this frame's vertex under this frame's palette,
// the vertex of a frame ago under the palette and matrix it had then, along the normal it
// had then. Compiled without webgpu_vertex.cmake's flip of Y, as the line's depth.
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 1
#include "skinning.inc.glsl"
#include "outline_hull.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;
layout(location = 8) in vec4 aHullNormal;

#include "transparent_block.glsl"

layout(std140, set = 0, binding = 2) uniform MotionHullPrev
{
    mat4 prevMvp;
} prev;

// The palette of a frame ago: this frame's again when the pose did not change.
layout(std140, set = 0, binding = 3) uniform SkinBonesPrev
{
    int uPrevSkinCount;
    int uPrevSkinPad0;
    int uPrevSkinPad1;
    int uPrevSkinPad2;
    mat4 uPrevBones[128];
};
#include "motion_prev_skin.glsl"

layout(location = 0) noperspective out vec3 vPrev;
layout(location = 1) out vec3 vObjectPos;

void main()
{
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    float width = u.color.a * clamp(aColor.a, 0.0, 1.0);

    vec3 position = aPosition;
    vec3 skinnedNormal = normal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, skinnedNormal, tangent);
    vObjectPos = position;
    vec4 clip = mhHullClip(u.mvp * vec4(position, 1.0), u.mvp * vec4(skinnedNormal, 0.0), width, u.invResolution, u.pad.y);

    vec3 prevPosition = mhPrevSkinPosition(aPosition);
    vec3 prevNormal = mhPrevSkinDirection(normal);
    vec4 prevClip =
        mhHullClip(prev.prevMvp * vec4(prevPosition, 1.0), prev.prevMvp * vec4(prevNormal, 0.0), width, u.invResolution, u.pad.y);
    vPrev = vec3(prevClip.xy, prevClip.w);

    clip.z *= kHullMotionNearer;
    gl_Position = clip;
}
