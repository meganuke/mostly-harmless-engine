#version 330 core
// The ink line of the Soft toon style (outline_hull.glsl). The pass draws back faces only.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;
// The normal the hull is pushed along, closed over hard edges (outline_hull.glsl).
layout(location = 8) in vec4 aHullNormal;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"
#include "outline_hull.glsl"

uniform mat4 uMVP;
// Where the vertex is in the world, for the scene's fog (fog.glsl).
out vec3 vFogPos;
uniform mat4 uModel;
// rgb: the ink colour times the material's tint. a: the width of the line.
uniform vec4 uColor;
uniform vec2 uInvResolution;
// The projection's vertical scale.
uniform float uFocal;

out vec2 vTexCoord;
out vec3 vObjectPos;
out vec3 vTint;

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
    float width = uColor.a * clamp(aColor.a, 0.0, 1.0);
    vFogPos = (uModel * vec4(position, 1.0)).xyz;
    gl_Position = mhHullClip(uMVP * vec4(position, 1.0), uMVP * vec4(normal, 0.0), width, uInvResolution, uFocal);
}
