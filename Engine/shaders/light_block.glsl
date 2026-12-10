// The frame lights of the OpenGL lighting shaders, as one std140 block on binding 2.
// The default uniform block cannot hold them: 512 lights are 10240 components and
// the fragment minimum is 1024. MAX_LIGHTS matches kMaxLights in Light.h.
#define MAX_LIGHTS 512

layout(std140) uniform LightBlock
{
    vec4 uLightPosType[MAX_LIGHTS];
    vec4 uLightColorIntensity[MAX_LIGHTS];
    vec4 uLightDirRange[MAX_LIGHTS];
    vec4 uLightSpot[MAX_LIGHTS];
    vec4 uLightShadow[MAX_LIGHTS];
};
