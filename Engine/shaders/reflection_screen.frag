#version 400 core

in vec2 vUv;

uniform sampler2D uAlbedo;
uniform sampler2D uNormal;
uniform sampler2D uDepth;
uniform sampler2D uLit;
uniform mat4 uInvViewProj;
uniform mat4 uViewProj;
uniform vec3 uViewPos;

out vec4 fragColor;

#include "normal_pack.glsl"
uniform vec4 uSky[20];
#define MH_SKY(i) uSky[i]
// The sky's picture (SkyImage.h), or a blank cube when it has none.
uniform samplerCube uSkyCube;
#define MH_SKY_CUBE uSkyCube
#include "sky.glsl"
// The sky occluder's shadow, so this pass computes the fallback the lighting pass added.
#include "shadow_atlas_gl.glsl"
#include "directional_cascade.glsl"
#define MH_SKY_VULKAN_DEPTH false
#include "sky_visibility.glsl"
#include "reflection_fallback.glsl"
#include "reflection_trace.glsl"

void main()
{
    fragColor = vec4(screenReflection(vUv, uInvViewProj, uViewProj, uViewPos, 0), 0.0);
}
