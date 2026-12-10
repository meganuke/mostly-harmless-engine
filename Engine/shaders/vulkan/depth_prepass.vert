#version 450
#extension GL_GOOGLE_include_directive : require
#include "instance.inc.glsl"
#define MH_SKIN_SET 2
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
} u;

void main()
{
    vec3 position = aPosition;
    vec3 normal = aNormal;
    vec3 tangent = aTangent;
    mhApplySkin(position, normal, tangent);
    // Same gl_Position as gbuffer.vert. Terrain draws bind the empty palette so
    // this early-out leaves the raw position, matching the unskinned terrain vertex.
    // aTexCoord and aBitangentSign stay declared so the vertex layout matches.
    gl_Position = mhInstanceMvp(u.mvp) * vec4(position, 1.0);
}
