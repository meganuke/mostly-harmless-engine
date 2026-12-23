#version 430 core

// OpenGL: the depths of the frame's meshes, out of the G-buffer and into the buffer the
// virtual geometry's compute programs read them from (VirtualGeometryDraw::sceneDepth): a
// float a pixel, uPitch of them a row. A triangle over the whole picture, drawn into a
// framebuffer with nothing attached, so the depth is read from a texture no draw is writing.

uniform sampler2D uDepth;
uniform int uPitch;

layout(std430, binding = 1) writeonly buffer SceneDepth
{
    float data[];
} uScene;

void main()
{
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    uScene.data[pixel.y * uPitch + pixel.x] = texelFetch(uDepth, pixel, 0).r;
}
