#version 330 core

layout(location = 0) in vec3 aPosition;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"

uniform mat4 uMVP;
uniform mat4 uWorld;

out vec3 vWorldPos;
out vec3 vObjectPos;

void main()
{
    vec3 position = aPosition;
    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vWorldPos = (uWorld * vec4(position, 1.0)).xyz;
    gl_Position = uMVP * vec4(position, 1.0);
}
