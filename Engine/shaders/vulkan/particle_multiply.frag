#version 450
#extension GL_GOOGLE_include_directive : require

// Multiply darkens the HDR pixel already behind the particle.
// The fragment is the factor, not a premultiplied color.

layout(location = 0) in vec2 vTexCoord;
layout(location = 1) in vec4 vColor;
layout(location = 0) out vec4 fragColor;

#include "fog_frame_vulkan.glsl"
layout(location = 2) in vec3 vFogPos;
#include "fog.glsl"

layout(set = 1, binding = 0) uniform sampler2D uAlbedo;

void mhForwardMain()
{
    vec4 albedo = texture(uAlbedo, vTexCoord) * vColor;
    vec3 factor = mix(vec3(1.0), clamp(albedo.rgb, 0.0, 1.0), clamp(albedo.a, 0.0, 1.0));
    fragColor = vec4(factor, 1.0);
}

void main()
{
    mhForwardMain();
    fragColor = mhFogForward(fragColor, vFogPos, MH_FOG_BLEND);
}
