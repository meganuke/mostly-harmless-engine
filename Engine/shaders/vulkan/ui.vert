#version 450

// Canvas-space UI vertex. Color is vertex*push.color.

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec4 vColor;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    vec4 color;
} u;

void main()
{
    vTexCoord = aTexCoord;
    vColor = aColor * u.color;
    gl_Position = u.mvp * vec4(aPosition, 1.0);
}
