#version 330 core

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

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    mhApplySkin(position, normal, tangent);
    // Same gl_Position as gbuffer.vert. Terrain draws bind the empty palette so
    // this early-out leaves the raw position, matching the unskinned terrain vertex.
    // aTexCoord and aBitangentSign stay declared so the vertex layout matches.
    gl_Position = uMVP * vec4(position, 1.0);
}
