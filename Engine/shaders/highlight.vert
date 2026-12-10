#version 330 core
// Skinned view rim for Highlight. The fragment color is the object's highlight color.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

#define MH_SKIN_GLSL330 1
#include "skinning.inc.glsl"

uniform mat4 uMVP;
uniform mat4 uModel;

out vec3 vNormal;
out vec3 vWorldPos;
out vec3 vObjectPos;

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;

    mat3 normalMatrix = transpose(inverse(mat3(uModel)));
    vec3 worldNormal = normalMatrix * normal;
    float normalLen2 = dot(worldNormal, worldNormal);
    vNormal = normalLen2 > 1.0e-8 ? worldNormal * inversesqrt(normalLen2) : vec3(0.0, 1.0, 0.0);
    vWorldPos = (uModel * vec4(position, 1.0)).xyz;
    gl_Position = uMVP * vec4(position, 1.0);
}
