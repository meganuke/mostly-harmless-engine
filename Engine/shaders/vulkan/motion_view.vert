#version 450

// WebGPU's motion pass for a mesh without a skeleton (motion.vert on the desktop). It draws
// over the G-buffer's depth with the matrix the G-buffer pass used (screenClip), so it lands
// on the same pixels; the previous position goes through the unflipped Vulkan clip, as
// motionPrevUv expects. The WebGPU compile negates clip Y once.

layout(location = 0) in vec3 inPosition;

layout(set = 0, binding = 0) uniform MotionBlock
{
    mat4 mvp;
    mat4 prevMvp;
} u;

// Screen-linear xy and w, divided in the fragment.
layout(location = 0) noperspective out vec3 vPrev;

void main()
{
    vec4 prevClip = u.prevMvp * vec4(inPosition, 1.0);
    vPrev = vec3(prevClip.xy, prevClip.w);
    gl_Position = u.mvp * vec4(inPosition, 1.0);
}
