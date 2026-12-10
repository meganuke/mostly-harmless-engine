#version 450
#extension GL_GOOGLE_include_directive : require
// outline_hull_view.vert for a skinned mesh. The palette is the one the G-buffer draw
// used, so the line follows the posed surface.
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
// The normal the hull is pushed along, closed over hard edges (outline_hull.glsl).
layout(location = 8) in vec4 aHullNormal;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec3 vObjectPos;
layout(location = 2) out vec3 vTint;
layout(location = 3) out vec3 vFogPos;

#include "transparent_block.glsl"

void main()
{
    vec3 position = aPosition;
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vTexCoord = aTexCoord;
    vTint = aColor.rgb;
    float width = u.color.a * clamp(aColor.a, 0.0, 1.0);
    vFogPos = (u.model * vec4(position, 1.0)).xyz;
    gl_Position = mhHullClip(u.mvp * vec4(position, 1.0), u.mvp * vec4(normal, 0.0), width, u.invResolution, u.pad.y);
}
