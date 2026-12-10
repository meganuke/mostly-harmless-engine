#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;

layout(location = 0) out vec3 vObjectPos;
layout(location = 1) out vec3 vWorldPos;
// For the clipped shadow (shadow_clip_view.frag): the albedo and the face mask.
layout(location = 2) out vec2 vTexCoord;

#include "shadow_view_block.glsl"

void main()
{
    vObjectPos = inPosition;
    vWorldPos = (u.model * vec4(inPosition, 1.0)).xyz;
    vTexCoord = inTexCoord;
    gl_Position = u.mvp * vec4(inPosition, 1.0);
}
