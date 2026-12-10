#version 450

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inUv;
layout(location = 0) out vec2 vUv;

void main()
{
    vUv = inUv;
    gl_Position = vec4(inPosition.xy, 0.0, 1.0);
}
