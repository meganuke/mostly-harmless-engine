#version 450

void main()
{
    vec2 pos = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    // Vulkan window depth is clip z. 0.0002 fails LESS against sky (0) and passes on scene.
    gl_Position = vec4(pos * 2.0 - 1.0, 0.0002, 1.0);
}
