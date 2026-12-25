#version 450
#extension GL_GOOGLE_include_directive : require
#include "instance.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
// The paint (Terrain::paint): red, green and blue are 1 less how much of the vertex the first
// three layers have, alpha 1 less how much of it is painted. Whole in alpha: none.
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec3 vN;
layout(location = 2) out vec3 vWorldPos;
layout(location = 3) out float vLocalY;
layout(location = 4) out vec4 vPaint;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 terrain0;
    vec4 terrain1;
} u;

void main()
{
    vTexCoord = aTexCoord;
    vLocalY = aPosition.y;
    vPaint = aColor;
    vec4 world = mhInstanceModel(u.model) * vec4(aPosition, 1.0);
    vWorldPos = world.xyz;

    mat3 normalMatrix = transpose(inverse(mat3(mhInstanceModel(u.model))));
    vN = normalize(normalMatrix * aNormal);

    gl_Position = mhInstanceMvp(u.mvp) * vec4(aPosition, 1.0);
}
