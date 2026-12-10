#version 450
#extension GL_GOOGLE_include_directive : require
#include "dissolve.glsl"
#include "transparent_block.glsl"

layout(location = 3) in vec3 vObjectPos;
layout(location = 0) out vec4 fragColor;

// The outline mask: the visible pixels of an outlined mesh, in the color the user picked.
void main()
{
    mhDissolveClip(vObjectPos, u.dissolve, u.dissolveStyle, u.sweepMinY, u.sweepHeight);
    fragColor = vec4(u.color.rgb, 1.0);
}
