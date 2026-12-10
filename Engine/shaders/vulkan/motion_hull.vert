#version 450
#extension GL_GOOGLE_include_directive : require
// The motion of the ink line (outline_hull.glsl), as motion_hull.vert for OpenGL: the hull
// of a mesh that moved or changed its pose, drawn into the motion target after the
// transparent pass wrote the line's depth. This frame's vertex is pushed as the line's
// colour pass pushes it, and the vertex of a frame ago under the matrix and palette it had
// then, along the normal it had then.
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"
#include "outline_hull.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;
layout(location = 8) in vec4 aHullNormal;

// The palette of the frame before: the skin set again as set 1, at another offset
// (motion.vert).
layout(std140, set = 1, binding = 0) uniform SkinBonesPrev
{
    int uPrevSkinCount;
    int uPrevSkinPad0;
    int uPrevSkinPad1;
    int uPrevSkinPad2;
    mat4 uPrevBones[128];
};
#include "motion_prev_skin.glsl"

layout(push_constant) uniform MotionHullPush
{
    mat4 mvp;
    mat4 prevMvp;
    vec2 invResolution;
    // The width of the line, as the colour pass has it in color.a.
    float width;
    // The projection's vertical scale.
    float focal;
    float dissolve;
    float dissolveStyle;
    float sweepMinY;
    float sweepHeight;
} u;

// Screen-linear xy and w, divided in the fragment.
layout(location = 0) noperspective out vec3 vPrev;
// For the dissolve, which drops the same pixels as on the line.
layout(location = 1) out vec3 vObjectPos;

void main()
{
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    float width = u.width * clamp(aColor.a, 0.0, 1.0);

    vec3 position = aPosition;
    vec3 skinnedNormal = normal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, skinnedNormal, tangent);
    vObjectPos = position;
    vec4 clip = mhHullClip(u.mvp * vec4(position, 1.0), u.mvp * vec4(skinnedNormal, 0.0), width, u.invResolution, u.focal);

    vec3 prevPosition = mhPrevSkinPosition(aPosition);
    vec3 prevNormal = mhPrevSkinDirection(normal);
    vec4 prevClip = mhHullClip(
        u.prevMvp * vec4(prevPosition, 1.0), u.prevMvp * vec4(prevNormal, 0.0), width, u.invResolution, u.focal);
    vPrev = vec3(prevClip.xy, prevClip.w);

    clip.z *= kHullMotionNearer;
    gl_Position = clip;
}
