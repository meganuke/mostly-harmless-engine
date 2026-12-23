// The surface of a LiquidVolume (LiquidVolume.h), drawn over the lit picture: one ray a
// pixel through the liquid's grid, where each cell holds how much liquid is around it (the
// mass the particles gave it in the last step). The surface is where that passes a part
// of the density at rest; past it the ray goes on to measure how much liquid is behind.
//
// The parent declares, before the include:
//   a uniform block with LIQUID_SURFACE_FIELDS, as uSurface
//   float liqCell(int index)      the mass of a cell (the w of the grid's vec4)
//   vec3 liqScene(vec2 uv)        the lit picture as it was before the liquid
//   float liqSceneDepth(vec2 uv)  the depth buffer
//   vec3 liqWorld(vec2 uv, float depth)  a pixel and a depth into the world
//   vec2 liqUv(vec4 clip)         a clip position into the picture's uv
//   vec2 liqPictureSize()         the picture's size, in pixels
// and MH_FOG(i) as uSurface.fog[i], then includes fog.glsl, liquid_density.glsl and
// liquid_surface_body.glsl.
// (Two files because the block needs the fields before the functions can be declared.)

#define LIQUID_SURFACE_FIELDS \
    mat4 invViewProj; \
    mat4 viewProj; \
    vec4 boxMin; \
    ivec4 grid; \
    vec4 color; \
    vec4 shade; \
    vec4 camera; \
    vec4 sunDir; \
    vec4 sunColor; \
    vec4 sky; \
    mat4 sunShadow[3]; \
    vec4 sunTile[3]; \
    vec4 shadowInfo; \
    vec4 fog[19];
// boxMin: xyz the lowest corner of the box, w the side of a cell (metres).
// grid: cells along each axis; w 0 for a LiquidVolume, 1 for a LiquidSurface, whose grid
//   is one cell deep, holds heights over its level (metres) and has its level in boxMin.y.
// color: rgb the liquid's colour, w how fast it hides what is behind (1 / metres).
// shade: x the mass of a cell at rest (a LiquidSurface: how far its waves reach from the
//   level, metres), y the part of it where the surface is, z 1 for a
//   flat look (the styles that draw in flat tones), w how far the picture behind bends.
// camera: xyz; w 1 for a granular material, which is drawn as a solid and not seen through.
// sunDir: xyz toward the sun, w 1 when there is one. sunColor: rgb; a, how much the
//   surface mirrors what the picture shows round it, 0 to 1.
// sky: rgb, what the surface mirrors and what lights it from all round; w, 1 when only the
// waves bend what is seen through it.
// sunShadow, sunTile: the sun's three shadow maps, a matrix and a tile of the atlas each
//   (directional_cascade.glsl). shadowInfo: x 1 when the sun has them, y the number of the
//   frame that turns the filter under TAA, z how dark the sun's shadow is, 0 to 1.
//
// For the shadows the parent also declares uShadowAtlas (a sampler2DShadow, or what stands
// for one), defines MH_SHADOW_MATRIX(i) and MH_SHADOW_TILE(i) as uSurface.sunShadow[i] and
// uSurface.sunTile[i], MH_SHADOW_PHASE as uSurface.shadowInfo.y and MH_LIQUID_VULKAN_DEPTH
// (true where the maps store depth 0..1), and includes directional_cascade.glsl.

