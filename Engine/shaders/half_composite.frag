#version 330 core

in vec2 vUv;

uniform sampler2D uHalf;

out vec4 fragColor;

void main()
{
    fragColor = texture(uHalf, vUv);
}
