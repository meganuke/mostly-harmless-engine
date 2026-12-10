#version 450
#extension GL_GOOGLE_include_directive : require
// WebGPU's distance fog as a pass of its own (distanceFogPass), as distance_fog.frag: under
// Disney, after the skin scatter, the indirect light and the screen reflection, which read the
// lit picture unfogged and are fogged with it, as on the desktop. The other styles fog in their
// light pass (scene_light_frame.glsl, mhSceneFog). The pipeline blends the colour in by its
// alpha and leaves the target's alpha, Disney's diffuse luminance, alone.
#include "world_from_depth.glsl"
#define MH_SCENE_FRAME_SEPARATE
#include "scene_light_frame.glsl"

layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

void main()
{
    // The G-buffer pixel of this lit pixel, as the light pass reads it.
    vec2 gUv = vec2(vUv.x, 1.0 - vUv.y);
    float depth = textureLod(MH_SCENE_DEPTH, gUv, 0.0).r;
    // Cleared reverse-Z depth: nothing was drawn here, the ray leaves the scene.
    bool background = depth <= 0.0001;
    vec3 worldPos;
    if (background)
    {
        vec3 ray = mhWorldFromDepthVk(gUv, 0.25, uFrame.invViewProj) - mhWorldFromDepthVk(gUv, 0.75, uFrame.invViewProj);
        float len = length(ray);
        worldPos = MH_FOG(3).xyz + (len > 0.000001 ? ray / len : MH_FOG(4).xyz);
    }
    else
    {
        worldPos = mhWorldFromDepthVk(gUv, depth, uFrame.invViewProj);
    }
    fragColor = mhFog(worldPos, background);
}
