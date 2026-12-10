#version 330 core
// Silhouette mask for the selection outline. The fragment writes a flat color.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"

uniform mat4 uMVP;
// The same position, to the last bit, in every program that draws this mesh: the base pass,
// the motion vectors and the outline mask test their depth for equality against another's.
invariant gl_Position;
uniform mat4 uModel;

out vec3 vObjectPos;

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    gl_Position = uMVP * vec4(position, 1.0);
}
