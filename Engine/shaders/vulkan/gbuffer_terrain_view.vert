#version 450

layout(location = 0) in vec3 aPosition;
layout(location = 2) in vec3 aNormal;
// The paint (Terrain::paint): red, green and blue are 1 less how much of the vertex the first
// three layers have, alpha 1 less how much of it is painted. Whole in alpha: none.
layout(location = 5) in vec4 aColor;

layout(location = 0) out vec3 vN;
layout(location = 1) out vec3 vWorldPos;
layout(location = 2) out float vLocalY;
layout(location = 3) out vec4 vPaint;

layout(std140, set = 0, binding = 0) uniform TerrainBlock
{
    mat4 mvp;
    mat4 model;
    vec4 color;
    vec4 terrain0;
    vec4 terrain1;
} u;

void main()
{
    vLocalY = aPosition.y;
    vPaint = aColor;
    vec4 world = u.model * vec4(aPosition, 1.0);
    vWorldPos = world.xyz;
    mat3 normalMatrix = transpose(inverse(mat3(u.model)));
    vN = normalize(normalMatrix * aNormal);
    gl_Position = u.mvp * vec4(aPosition, 1.0);
}
