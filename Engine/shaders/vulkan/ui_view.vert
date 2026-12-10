#version 450
#extension GL_GOOGLE_include_directive : require

// Canvas-space UI vertex. Color is vertex * uniform color.
// The WebGPU compile negates clip Y once. The uniform's Y row is stored
// flipped so this position stays Y-up. z is parked inside the clip volume.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec4 vColor;

#include "ui_block.glsl"

void main()
{
    vTexCoord = aTexCoord;
    vColor = aColor * u.color;
    gl_Position = u.mvp * vec4(aPosition, 1.0);
    gl_Position.z = 0.5 * gl_Position.w;
}
