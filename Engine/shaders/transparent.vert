#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"

uniform mat4 uMVP;
// Where the vertex is in the world, for the scene's fog (fog.glsl).
out vec3 vFogPos;
uniform mat4 uModel;
uniform vec4 uColor;

out vec2 vTexCoord;
out vec4 vColor;
out vec3 vObjectPos;

void main()
{
    vec3 position = aPosition;
    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vTexCoord = aTexCoord;
    vColor = aColor * uColor;
    vFogPos = (uModel * vec4(position, 1.0)).xyz;
    gl_Position = uMVP * vec4(position, 1.0);
}
