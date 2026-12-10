#version 450
#extension GL_GOOGLE_include_directive : require
#include "instance.inc.glsl"
#define MH_SKIN_SET 0
#define MH_SKIN_BINDING 0
#include "skinning.inc.glsl"

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 0) out vec3 vViewPos;
// Directional and spot cutout shadows pass alphaCutoff here. Point lights do not use this shader.
layout(location = 1) out float vFar;
layout(location = 2) out vec3 vObjectPos;
layout(location = 3) out vec2 vTexCoord;

layout(push_constant) uniform Push
{
    mat4 mvp;
    mat4 model;
} uPush;

void main()
{
    vTexCoord = aTexCoord;
    vec3 position = aPosition;
    vec3 normal = vec3(0.0);
    vec3 tangent = vec3(0.0);
    mhApplySkin(position, normal, tangent);
    vObjectPos = position;
    vViewPos = (mhInstanceModel(uPush.model) * vec4(position, 1.0)).xyz;
    vFar = uPush.model[3][3];
    gl_Position = mhInstanceLightMvp(uPush.mvp) * vec4(position, 1.0);
}
