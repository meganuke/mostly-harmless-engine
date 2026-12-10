#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec3 vObjectPos;
layout(location = 3) out vec3 vFogPos;

#include "transparent_block.glsl"

// This shader does not skin: the position is the vertex's own.
void main()
{
    vec3 position = aPosition;
    vObjectPos = position;
    vTexCoord = aTexCoord;
    vColor = aColor * u.color;
    vFogPos = (u.model * vec4(position, 1.0)).xyz;
    gl_Position = u.mvp * vec4(position, 1.0);
}
