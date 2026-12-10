#version 330 core

// Clip z that lands on window depth 0.0002. The value depends on the clip range,
// so the renderer passes it.
uniform float uClipZ;

void main()
{
    vec2 pos = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    // Reverse-Z window depth 0.0002. LESS then passes on scene depth and fails on sky.
    gl_Position = vec4(pos * 2.0 - 1.0, uClipZ, 1.0);
}
