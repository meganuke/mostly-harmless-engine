#version 330 core

// Canvas-space UI vertex. Color is vertex*uColor.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

uniform mat4 uMVP;
uniform vec4 uColor;

out vec2 vTexCoord;
out vec4 vColor;

void main()
{
    vTexCoord = aTexCoord;
    vColor = aColor * uColor;
    gl_Position = uMVP * vec4(aPosition, 1.0);
}
