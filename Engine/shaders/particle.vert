#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
layout(location = 5) in vec4 aColor;

uniform mat4 uMVP;
// Where the vertex is in the world, for the scene's fog (fog.glsl).
out vec3 vFogPos;
uniform mat4 uModel;
uniform vec4 uColor;

out vec2 vTexCoord;
out vec4 vColor;
// What the emitter packs per card (particle_surface.glsl).
flat out vec3 vFrameStep;
flat out vec3 vEdge;
flat out float vPacked;

void main()
{
    vTexCoord = aTexCoord;
    vColor = aColor * uColor;
    vFrameStep = aNormal;
    vEdge = aTangent;
    vPacked = aBitangentSign;
    vFogPos = (uModel * vec4(aPosition, 1.0)).xyz;
    gl_Position = uMVP * vec4(aPosition, 1.0);
}
