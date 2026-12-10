#version 450
#extension GL_GOOGLE_include_directive : require

layout(location = 0) in vec3 inPosition;
layout(location = 1) in vec2 inTexCoord;
// InstanceMatrices::world, a column an attribute (RenderSystem::drawMeshInstances).
layout(location = 8) in vec4 inWorld0;
layout(location = 9) in vec4 inWorld1;
layout(location = 10) in vec4 inWorld2;
layout(location = 11) in vec4 inWorld3;

layout(location = 0) out vec3 vObjectPos;
layout(location = 1) out vec3 vWorldPos;
// For the clipped shadow (shadow_clip_view.frag): the albedo and the face mask.
layout(location = 2) out vec2 vTexCoord;

#include "shadow_view_block.glsl"

// A copy of a run: the block's mvp is the map's matrix alone, and the world is the copy's.
void main()
{
    mat4 world = mat4(inWorld0, inWorld1, inWorld2, inWorld3);
    vObjectPos = inPosition;
    vWorldPos = (world * vec4(inPosition, 1.0)).xyz;
    vTexCoord = inTexCoord;
    gl_Position = u.mvp * world * vec4(inPosition, 1.0);
}
