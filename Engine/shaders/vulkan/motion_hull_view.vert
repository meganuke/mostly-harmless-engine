#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's motion of the ink line (motion_hull.vert on the desktop): the hull of a mesh that
// moved, drawn into the velocity over the depth the line's depth pass wrote
// (hullDepthPass). This frame's vertex is pushed as the line's colour pass pushes it, with
// the line's own block, and the vertex of a frame ago under the matrix it had then. Compiled
// without webgpu_vertex.cmake's flip of Y, as the line's depth: its Vulkan clip matrix then
// lands in the G-buffer's rows.
#include "outline_hull.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;
layout(location = 8) in vec4 aHullNormal;

// The line's block: color.a its width, pad.y the projection's vertical scale.
#include "transparent_block.glsl"

// The clip the mesh had a frame ago, with this frame's jitter on it.
layout(std140, set = 0, binding = 2) uniform MotionHullPrev
{
    mat4 prevMvp;
} prev;

// Screen-linear xy and w, divided in the fragment.
layout(location = 0) noperspective out vec3 vPrev;
// For the dissolve, which drops the same pixels as on the line.
layout(location = 1) out vec3 vObjectPos;

void main()
{
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    float width = u.color.a * clamp(aColor.a, 0.0, 1.0);
    vObjectPos = aPosition;
    vec4 clip = mhHullClip(u.mvp * vec4(aPosition, 1.0), u.mvp * vec4(normal, 0.0), width, u.invResolution, u.pad.y);
    vec4 prevClip =
        mhHullClip(prev.prevMvp * vec4(aPosition, 1.0), prev.prevMvp * vec4(normal, 0.0), width, u.invResolution, u.pad.y);
    vPrev = vec3(prevClip.xy, prevClip.w);
    clip.z *= kHullMotionNearer;
    gl_Position = clip;
}
