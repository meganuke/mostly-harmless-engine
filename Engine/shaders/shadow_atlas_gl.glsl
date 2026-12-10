// OpenGL: the shadow atlas and what places each map in it (Render/ShadowAtlas.h).
// Include this, then directional_cascade.glsl, then cube_shadow.glsl: the desktop
// include is one level deep, so a parent lists them itself.
// Binding point 1 is set when the program links.
layout(std140) uniform ShadowMatrices
{
    // slot * 6 + face, for the 16 lights that can cast.
    mat4 shadowMatrix[96];
    // The tile of that map: xy its corner and zw its size, in atlas uv. zw 0: no map.
    vec4 shadowTile[96];
    // x: the number of the frame that turns the filter under TAA, and 0 without it
    // (shadowPixelTurn in directional_cascade.glsl).
    vec4 shadowParams;
};
uniform sampler2DShadow uShadowAtlas;
#define MH_SHADOW_MATRIX(i) shadowMatrix[i]
#define MH_SHADOW_TILE(i) shadowTile[i]
#define MH_SHADOW_PHASE shadowParams.x
