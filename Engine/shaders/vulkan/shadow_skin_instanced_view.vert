#version 450
#extension GL_GOOGLE_include_directive : require
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 1
#include "skinning.inc.glsl"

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

// Palette matches the geometry draw. Skin runs before the map's matrix.
// The WebGPU compile negates clip Y once.
// A copy of a run: the block's mvp is the map's matrix alone, and the world is the copy's.
void main()
{
    mat4 world = mat4(inWorld0, inWorld1, inWorld2, inWorld3);
    vec3 position = inPosition;
    vec3 normal = vec3(0.0, 1.0, 0.0);
    vec3 tangent = vec3(1.0, 0.0, 0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vWorldPos = (world * vec4(position, 1.0)).xyz;
    vTexCoord = inTexCoord;
    gl_Position = u.mvp * world * vec4(position, 1.0);
}
