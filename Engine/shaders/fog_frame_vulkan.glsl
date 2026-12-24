// The Vulkan frame block (FrameUBO in VulkanRenderSystem.h) up to the scene's fog, for the
// transparent shaders, which read nothing else of it. Every member before the fog is here
// so the fog lands on its std140 offset; keep it in step with FrameUBO.
layout(set = 0, binding = 0) uniform Frame
{
    vec4 viewPos;
    vec4 lightCount;
    vec4 ambient;
    vec4 background;
    mat4 invViewProj;
    vec4 lightPosType[512];
    vec4 lightColorIntensity[512];
    vec4 lightDirRange[512];
    vec4 lightSpot[512];
    vec4 lightShadow[512];
    mat4 shadowMatrix[16 * 6];
    vec4 sky[20];
    vec4 shadowTile[16 * 6];
    vec4 shadowParams;
    vec4 style[4];
    // The scene's fog (Fog.h, fog.glsl).
    vec4 fog[19];
} uFrame;
#define MH_FOG(i) uFrame.fog[i]
// The fog's own picture (fog.glsl, mhFogLit): binding 2 of the frame set. A pass drawn at
// half size defines MH_FOG_SHADE_SCALE 1.0 before this. The passes that make the picture or
// fog the surfaces define MH_FOG_NO_PICTURE: they read the block alone.
#ifndef MH_FOG_NO_PICTURE
layout(set = 0, binding = 2) uniform sampler2D uFogShade;
#define MH_FOG_SHADE_TEXTURE uFogShade
#endif

// How the pipeline blends this draw into what is behind it (fog.glsl, mhFogForward),
// set per pipeline by VulkanPipelines::createUnlitMeshPipeline.
layout(constant_id = 0) const int kFogBlend = 0;
#define MH_FOG_BLEND kFogBlend
