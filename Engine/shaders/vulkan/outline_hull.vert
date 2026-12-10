#version 450
#extension GL_GOOGLE_include_directive : require
// The ink line of the Soft toon style (outline_hull.glsl). The pipeline draws back faces only.
#define MH_SKIN_SET 2
#define MH_SKIN_BINDING 0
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

layout(push_constant) uniform PushConstants
{
    layout(offset = 0) mat4 mvp;
    layout(offset = 64) mat4 model;
    // rgb: the ink colour times the material's tint. a: the width of the line.
    layout(offset = 128) vec4 color;
    layout(offset = 144) vec2 invResolution;
    // The projection's vertical scale. The float before it is the time.
    layout(offset = 156) float focal;
} u;

void main()
{
    vec3 position = aPosition;
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vTexCoord = aTexCoord;
    // The vertex colour: rgb tints the line like the surface under it, and alpha is how
    // much of the material's line this vertex has, so a line can thin out and stop.
    vTint = aColor.rgb;
    float width = u.color.a * clamp(aColor.a, 0.0, 1.0);
    vFogPos = (u.model * vec4(position, 1.0)).xyz;
    gl_Position = mhHullClip(u.mvp * vec4(position, 1.0), u.mvp * vec4(normal, 0.0), width, u.invResolution, u.focal);
}
