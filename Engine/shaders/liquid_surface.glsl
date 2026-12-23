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
    mat4 shadowMap[15]; \
    vec4 shadowTile[15]; \
    vec4 shadowInfo; \
    vec4 fog[19]; \
    vec4 lampPos[6]; \
    vec4 lampColor[6]; \
    vec4 lampDir[6]; \
    vec4 lampCone[6];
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
// shadowMap, shadowTile: shadow maps, a matrix and a tile of the atlas each
//   (directional_cascade.glsl): the sun's three, then those of the lamps. shadowInfo: x 1
//   when the sun has its three, y the number of the frame that turns the filter under TAA,
//   z how dark the sun's shadow is, 0 to 1, w how many lamps there are.
// The lamps are the point and spot lights of a liquid that takes them one by one
//   (LiquidSurfaceDraw::localLights), up to six.
//   lampPos: xyz, w the range. lampColor: rgb the colour times the intensity, a 0 for a
//   point light and 2 for a spot. lampDir: xyz where a spot points, w how dark its shadow
//   is (0: it casts none). lampCone: x and y the cosines of a spot's inner and outer cone,
//   z its first shadow map (one for a spot, six for a point light) or -1, w its filter: 0
//   hard, 1 to 3 soft at low, medium and high.
//
// For the shadows the parent also declares uShadowAtlas (a sampler2DShadow, or what stands
// for one), defines MH_SHADOW_MATRIX(i) and MH_SHADOW_TILE(i) as uSurface.shadowMap[i] and
// uSurface.shadowTile[i], MH_SHADOW_PHASE as uSurface.shadowInfo.y and MH_LIQUID_VULKAN_DEPTH
// (true where the maps store depth 0..1), and includes directional_cascade.glsl,
// cube_shadow.glsl and light_vector.glsl.

