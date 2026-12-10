#version 450

// Vulkan clip: y = -1 is the top of the framebuffer. The WebGPU vertex compile
// negates gl_Position.y once after this entry point.
void main()
{
    const vec2 position[3] = vec2[3](
        vec2(-0.8, -0.9),
        vec2(0.8, -0.9),
        vec2(0.0, -0.1));
    gl_Position = vec4(position[gl_VertexIndex], 0.0, 1.0);
}
