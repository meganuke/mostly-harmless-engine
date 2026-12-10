#version 450

// Depth test only. The pipeline color write mask is off.
layout(location = 0) out vec4 outAlbedo;
layout(location = 1) out vec4 outNormal;

void main()
{
    outAlbedo = vec4(0.0);
    outNormal = vec4(0.0);
}
