#version 450

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec2 vTexCoord;
layout(location = 1) out vec4 vColor;
layout(location = 2) out vec3 vFogPos;
// What the emitter packs per card (particle_surface.glsl).
layout(location = 3) flat out vec3 vFrameStep;
layout(location = 4) flat out vec3 vEdge;
layout(location = 5) flat out float vPacked;

layout(push_constant) uniform PushConstants
{
    mat4 mvp;
    mat4 model;
    vec4 color;
} u;

void main()
{
    vTexCoord = aTexCoord;
    vColor = aColor * u.color;
    vFrameStep = aNormal;
    vEdge = aTangent;
    vPacked = aBitangentSign;
    vFogPos = (u.model * vec4(aPosition, 1.0)).xyz;
    gl_Position = u.mvp * vec4(aPosition, 1.0);
}
