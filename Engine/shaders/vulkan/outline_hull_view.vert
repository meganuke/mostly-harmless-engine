#version 450
#extension GL_GOOGLE_include_directive : require
// The ink line of the Soft toon style for WebGPU (outline_hull.glsl). The pipeline draws
// back faces only.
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

// color is the ink colour times the material's tint, with the width of the line in its
// alpha. pad.y is the projection's vertical scale.
#include "transparent_block.glsl"

void main()
{
    vObjectPos = aPosition;
    vTexCoord = aTexCoord;
    // The vertex colour: rgb tints the line like the surface under it, and alpha is how
    // much of the material's line this vertex has, so a line can thin out and stop.
    vTint = aColor.rgb;
    float width = u.color.a * clamp(aColor.a, 0.0, 1.0);
    vFogPos = (u.model * vec4(aPosition, 1.0)).xyz;
    vec3 normal = mhHullNormal(aHullNormal, aNormal);
    gl_Position = mhHullClip(u.mvp * vec4(aPosition, 1.0), u.mvp * vec4(normal, 0.0), width, u.invResolution, u.pad.y);
}
