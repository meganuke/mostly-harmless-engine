// The Vulkan UI push block, as one std140 uniform. Offsets match UiPush:
// mvp 0, color 64, time 80, fx color 96, ops 112, 128, 144.
layout(std140, set = 0, binding = 0) uniform UiBlock
{
    mat4 mvp;
    vec4 color;
    float time;
    float pad0;
    float pad1;
    float pad2;
    vec4 fxColor;
    vec4 fx0;
    vec4 fx1;
    vec4 fx2;
} u;
