#version 330 core

layout(location = 0) in vec3 aPosition;
layout(location = 1) in vec2 aTexCoord;
layout(location = 2) in vec3 aNormal;
layout(location = 3) in vec3 aTangent;
layout(location = 4) in float aBitangentSign;
// The paint (Terrain::paint): red, green and blue are 1 less how much of the vertex the first
// three layers have, alpha 1 less how much of it is painted. Whole in alpha: none.
layout(location = 5) in vec4 aColor;

uniform mat4 uMVP;
// The same position, to the last bit, in every program that draws this mesh: the base pass,
// the motion vectors and the outline mask test their depth for equality against another's.
invariant gl_Position;
uniform mat4 uModel;

out vec2 vTexCoord;
out vec3 vN;
out vec3 vWorldPos;
out float vLocalY;
out vec4 vPaint;

void main()
{
    vTexCoord = aTexCoord;
    vLocalY = aPosition.y;
    vPaint = aColor;
    vec4 world = uModel * vec4(aPosition, 1.0);
    vWorldPos = world.xyz;

    mat3 normalMatrix = transpose(inverse(mat3(uModel)));
    vN = normalize(normalMatrix * aNormal);

    gl_Position = uMVP * vec4(aPosition, 1.0);
}
