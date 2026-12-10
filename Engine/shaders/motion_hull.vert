#version 330 core
// The motion of the ink line (outline_hull.glsl): the hull of a mesh that moved or changed
// its pose, drawn into the motion target after the transparent pass wrote the line's
// depth. This frame's vertex is pushed as the line's colour pass pushes it, and the
// vertex of a frame ago under the matrix and palette it had then, along the normal it had
// then, so a line that stands still beside its mesh has no motion of its own.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;
layout(location = 8) in vec4 aHullNormal;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"
#include "outline_hull.glsl"

// The palette this instance had a frame ago (binding 3), as motion.vert reads it.
layout(std140) uniform SkinBonesPrev
{
    int uPrevSkinCount;
    int uPrevSkinPad0;
    int uPrevSkinPad1;
    int uPrevSkinPad2;
    mat4 uPrevBones[128];
};
#include "motion_prev_skin.glsl"

uniform mat4 uMVP;
uniform mat4 uPrevMVP;
// The width of the line, as the colour pass has it in uColor.a.
uniform float uWidth;
uniform vec2 uInvResolution;
uniform float uFocal;

// Screen-linear xy and w, divided in the fragment.
noperspective out vec3 vPrev;
// For the dissolve, which drops the same pixels as on the line.
out vec3 vObjectPos;

void main()
{
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    float width = uWidth * clamp(aColor.a, 0.0, 1.0);

    vec3 position = aPosition;
    vec3 skinnedNormal = normal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, skinnedNormal, tangent);
    vObjectPos = position;
    vec4 clip = mhHullClip(uMVP * vec4(position, 1.0), uMVP * vec4(skinnedNormal, 0.0), width, uInvResolution, uFocal);

    vec3 prevPosition = mhPrevSkinPosition(aPosition);
    vec3 prevNormal = mhPrevSkinDirection(normal);
    vec4 prevClip =
        mhHullClip(uPrevMVP * vec4(prevPosition, 1.0), uPrevMVP * vec4(prevNormal, 0.0), width, uInvResolution, uFocal);
    vPrev = vec3(prevClip.xy, prevClip.w);

    clip.z *= kHullMotionNearer;
    gl_Position = clip;
}
