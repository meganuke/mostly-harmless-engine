// Camera G-buffer depth is reverse-Z. The hardware clear is 0 (far). A drawn
// sample is greater than that. Shadow maps stay standard Z and do not use this.
bool isSkyDepth(float depth)
{
    return depth <= 0.0001;
}

// The shadow atlas (Render/ShadowAtlas.h). Every shadow map of the frame is a square
// tile of one depth image, uShadowAtlas, which the parent declares as a
// sampler2DShadow. A tile is a vec4: xy its corner and zw its size, in atlas uv, and
// zw 0 for a map that was not given one. The parent also defines MH_SHADOW_TILE(i)
// and MH_SHADOW_MATRIX(i), the tile and the matrix of map i, i being
// slot * 6 + face. A directional light's cascades are faces 0, 1 and 2, a spot's one
// map is face 0, and a point light's cube faces are 0 to 5 (cube_shadow.glsl).
// MH_SHADOW_PHASE is a number of the frame for shadowPixelTurn.
//
// How the atlas is read: MH_SHADOW_COMPARE is one compare, a lit amount, and
// MH_SHADOW_DEPTH a stored depth (the PCSS search). WebGPU defines both before the include:
// its compare reads level 0 explicitly, since WGSL allows an implicit-level compare only in
// uniform control flow, and its depth is a load from the same texture.
#ifndef MH_SHADOW_COMPARE
#define MH_SHADOW_COMPARE(uv, depth) texture(uShadowAtlas, vec3((uv), (depth)))
#endif
#ifndef MH_SHADOW_DEPTH
#define MH_SHADOW_DEPTH(uv) texture(uShadowAtlasDepth, (uv)).r
#endif
// Whether this call may take the PCSS (MH_SHADOW_PCSS). The desktop defines it only in the
// pass of the sun's mask; WebGPU, whose light pass reads every light, turns it on for the sun.
#ifndef MH_SHADOW_PCSS_ON
#define MH_SHADOW_PCSS_ON true
#endif

// Texels along the edge of a tile.
float shadowTileTexels(vec4 tile)
{
    return tile.z * float(textureSize(uShadowAtlas, 0).x);
}

// uv in 0..1 inside a map to atlas uv, held half a texel inside the tile: the linear
// compare of a tap on the edge would otherwise read the next tile.
vec2 shadowAtlasUv(vec4 tile, vec2 uv)
{
    vec2 inset = 0.5 / vec2(textureSize(uShadowAtlas, 0));
    return tile.xy + clamp(uv * tile.zw, inset, tile.zw - inset);
}

float shadowCascadeEdge(mat4 lightMatrix, vec3 worldPos)
{
    vec4 clip = lightMatrix * vec4(worldPos, 1.0);
    vec2 ndc = clip.xy / clip.w;
    return max(abs(ndc.x), abs(ndc.y));
}

// Vogel disk inside the unit circle. index is 0..count-1. The last tap sits on
// radius. radius is in uv of the map: texels / the tile's edge. turn rotates the
// whole disk, in radians.
vec2 shadowDiskOffset(int index, int count, float radius, float turn)
{
    float angle = float(index) * 2.39996323 + turn;
    float reach = sqrt(float(index + 1) / float(count)) * radius;
    return vec2(cos(angle), sin(angle)) * reach;
}

// Interleaved gradient noise: 0..1, and close to evenly spread over any small block of
// pixels, which a white noise is not.
float shadowPixelNoise(vec2 pixel)
{
    return fract(52.9829189 * fract(dot(pixel, vec2(0.06711056, 0.00583715))));
}

// The turn of this pixel's filter disk, in radians. Every pixel turns its disk by its
// own angle, so the steps a few taps leave across a penumbra come out as a fine grain
// in place of bands. MH_SHADOW_PHASE is 0 while nothing averages frames, so the grain
// stays where it is. Under TAA it is the number of the frame: each one draws another
// grain and the resolve averages them into a smooth penumbra.
float shadowPixelTurn()
{
    return 6.2831853 * shadowPixelNoise(gl_FragCoord.xy + 5.588238 * MH_SHADOW_PHASE);
}

// The bias is in metres and is sized from the texel this map covers at the
// receiver, so it is the same few texels on every cascade and at any distance
// from a spot. The receiver moves along its normal by the filter radius plus one
// texel as the surface turns away from the light, and one texel toward the
// light. The map itself already carries the slope-scaled raster bias.
const float kShadowDepthBiasTexels = 1.0;
const float kShadowNormalBiasTexels = 1.0;

// World width of one texel of this map at worldPos. An orthographic map has
// w = 1. A spot map widens with the distance along its axis. texels is the edge
// of the map's tile.
float shadowTexelWorld(mat4 lightMatrix, vec3 worldPos, float texels)
{
    vec4 clip = lightMatrix * vec4(worldPos, 1.0);
    float scale = length(vec3(lightMatrix[0][0], lightMatrix[1][0], lightMatrix[2][0]));
    return 2.0 * abs(clip.w) / (max(scale, 0.000001) * max(texels, 1.0));
}

// Returns a lit amount in 0..1, or -1 when worldPos is outside this cascade.
// The atlas sampler compares in hardware with a linear filter: one tap is the
// weighted compare of the four texels around it, so it already returns a lit
// amount in 0..1. Hard is one tap. Soft averages a disk of them: Low 4 taps,
// Medium 8, High 16.
//
// The disk radius is a length in metres (shadowSoftRadiusTexels), so the
// penumbra is the same width on every cascade instead of growing with the
// texel. It is capped in texels so the taps stay close enough to overlap: on a
// map whose texel is finer than the radius needs (the 16 m cascade, a spot) the
// cap decides, and on a coarse map (the 256 m cascade) the radius falls under
// one texel and the linear compare is the whole penumbra.
const float kShadowSoftRadiusLow = 0.012;
const float kShadowSoftRadiusMedium = 0.024;
const float kShadowSoftRadiusHigh = 0.035;
const float kShadowSoftCapLow = 1.5;
const float kShadowSoftCapMedium = 3.0;
const float kShadowSoftCapHigh = 4.5;

// Disk radius in texels of a map whose texel is `texel` metres wide.
float shadowSoftRadiusTexels(float quality, float texel)
{
    float reach = kShadowSoftRadiusHigh;
    float cap = kShadowSoftCapHigh;
    if (quality < 0.5)
    {
        reach = kShadowSoftRadiusLow;
        cap = kShadowSoftCapLow;
    }
    else if (quality < 1.5)
    {
        reach = kShadowSoftRadiusMedium;
        cap = kShadowSoftCapMedium;
    }
    return min(reach / max(texel, 0.000001), cap);
}

// Where worldPos falls in a map, after the bias: uv in 0..1 and the depth to compare.
// False outside the map, or when the map has no tile.
bool shadowMapPlace(mat4 lightMatrix, vec4 tile, vec3 worldPos, vec3 N, vec3 L, float radiusTexels, bool vulkanDepth, out vec2 uv, out float current)
{
    uv = vec2(0.0);
    current = 0.0;
    if (tile.z <= 0.0)
    {
        return false;
    }
    float texel = shadowTexelWorld(lightMatrix, worldPos, shadowTileTexels(tile));
    float slope = 1.0 - clamp(dot(N, L), 0.0, 1.0);
    vec3 biased = worldPos
        + N * (texel * (kShadowNormalBiasTexels + radiusTexels) * slope)
        + L * (texel * kShadowDepthBiasTexels);

    vec4 clip = lightMatrix * vec4(biased, 1.0);
    vec3 ndc = clip.xyz / clip.w;
    if (ndc.x < -1.0 || ndc.x > 1.0 || ndc.y < -1.0 || ndc.y > 1.0)
    {
        return false;
    }
    if (vulkanDepth)
    {
        if (ndc.z < 0.0 || ndc.z > 1.0)
        {
            return false;
        }
    }
    else if (ndc.z < -1.0 || ndc.z > 1.0)
    {
        return false;
    }
    uv = ndc.xy * 0.5 + 0.5;
    current = vulkanDepth ? ndc.z : ndc.z * 0.5 + 0.5;
    return true;
}

// The filter with its tap count and its radius in texels given. taps 1 is one hardware tap.
// turn rotates the disk (shadowDiskOffset). Returns a lit amount in 0..1, or -1 when
// worldPos is outside this map.
float sampleShadowCascadeDisk(mat4 lightMatrix, vec4 tile, vec3 worldPos, vec3 N, vec3 L, int taps, float radiusTexels, float turn, bool vulkanDepth)
{
    vec2 uv;
    float current;
    if (!shadowMapPlace(lightMatrix, tile, worldPos, N, L, radiusTexels, vulkanDepth, uv, current))
    {
        return -1.0;
    }
    if (taps <= 1)
    {
        return MH_SHADOW_COMPARE(shadowAtlasUv(tile, uv), current);
    }
    float radius = radiusTexels / shadowTileTexels(tile);
    float lit = 0.0;
    for (int i = 0; i < 16; ++i)
    {
        if (i >= taps)
        {
            break;
        }
        vec2 suv = uv + shadowDiskOffset(i, taps, radius, turn);
        lit += MH_SHADOW_COMPARE(shadowAtlasUv(tile, suv), current);
    }
    return lit / float(taps);
}

// A light's own filter: Hard is one tap, Soft is the disk for its quality, turned by
// the pixel.
float sampleShadowCascade(mat4 lightMatrix, vec4 tile, vec3 worldPos, vec3 N, vec3 L, float soft, float quality, bool vulkanDepth)
{
    int taps = 1;
    float radiusTexels = 0.0;
    float turn = 0.0;
    if (soft >= 0.5)
    {
        taps = quality < 0.5 ? 4 : (quality < 1.5 ? 8 : 16);
        radiusTexels = shadowSoftRadiusTexels(quality, shadowTexelWorld(lightMatrix, worldPos, shadowTileTexels(tile)));
        turn = shadowPixelTurn();
    }
    return sampleShadowCascadeDisk(lightMatrix, tile, worldPos, N, L, taps, radiusTexels, turn, vulkanDepth);
}

#ifdef MH_SHADOW_PCSS
// Contact hardening for a directional light (percentage-closer soft shadows). A parent
// that wants it defines MH_SHADOW_PCSS and declares uShadowAtlasDepth: the atlas once
// more, as a sampler2D that returns the stored depth. Only the pass that draws the
// sun's shadow mask does.
//
// The light is a disk in the sky. MH_SHADOW_SUN_SPREAD is the tangent of its angular
// radius, which the parent reads from the light (LightData::angularDiameterDegrees,
// in lightSpot.w): by default 1 degree, a diameter of 2, about four suns, so the effect
// reads at the scale of a room. An occluder h metres toward the light hides part of that
// disk from every point within h * spread of the edge of its shadow, so that is the
// radius of the penumbra: with the default, nothing where a wall meets the floor, 3.5 cm
// under a head 2 m up, 12 cm under a roof 7 m up. It stops growing there, at
// kShadowPenumbraMax, whatever the spread: 16 texels of the 16 m cascade, past which the
// taps are too far apart to cover the disk, and 4 of the 64 m cascade, so the two agree
// where they meet. kShadowPenumbraCapTexels holds a finer map to the same 16 texels. A
// spread of 0 finds no occluder and keeps the one-texel disk next to it.
#ifndef MH_SHADOW_SUN_SPREAD
#define MH_SHADOW_SUN_SPREAD 0.0175
#endif
const float kShadowPenumbraMax = 0.125;
const float kShadowPenumbraCapTexels = 16.0;
// The radius next to the occluder: one texel, which hides the grid of the map.
const float kShadowPenumbraMinTexels = 1.0;
const int kShadowBlockerTaps = 16;

// The sun's shadow in one cascade with a penumbra as wide as its occluder is far.
// False when the map is too coarse for it: a texel of the 256 m cascade is as wide as
// the widest penumbra, 12.5 cm. True otherwise, with lit in 0..1, or -1 outside the map.
bool shadowSunPenumbra(mat4 lightMatrix, vec4 tile, vec3 worldPos, vec3 N, vec3 L, bool vulkanDepth, out float lit)
{
    lit = -1.0;
    float texels = shadowTileTexels(tile);
    float texel = shadowTexelWorld(lightMatrix, worldPos, texels);
    float reach = min(kShadowPenumbraMax / max(texel, 0.000001), kShadowPenumbraCapTexels);
    if (reach < 2.0)
    {
        return false;
    }
    vec2 uv;
    float current;
    if (!shadowMapPlace(lightMatrix, tile, worldPos, N, L, kShadowPenumbraMinTexels, vulkanDepth, uv, current))
    {
        return true;
    }
    float turn = shadowPixelTurn();
    // Stored depth per metre along the light. The map is orthographic: depth is linear.
    float depthPerMetre =
        length(vec3(lightMatrix[0][2], lightMatrix[1][2], lightMatrix[2][2])) * (vulkanDepth ? 1.0 : 0.5);

    // The search for occluders. A texel counts when it is in front of the receiver and
    // inside the cone the light's disk opens from it: only from there can it hide any
    // of the disk. The cone is what keeps the receiver's own surface out, which on a
    // slope is in front of it on the uphill side but never that far in front. The taps
    // crowd the centre, half a texel apart along the radius, so a narrow cone still
    // holds one.
    float spread = max(float(MH_SHADOW_SUN_SPREAD), 0.0);
    float gapSum = 0.0;
    float found = 0.0;
    for (int i = 0; i < kShadowBlockerTaps; ++i)
    {
        float away = (float(i) + 0.5) / float(kShadowBlockerTaps) * reach;
        float angle = float(i) * 2.39996323 + turn;
        vec2 suv = uv + vec2(cos(angle), sin(angle)) * (away / texels);
        float stored = MH_SHADOW_DEPTH(shadowAtlasUv(tile, suv));
        float gap = (current - stored) / max(depthPerMetre, 0.000001);
        if (spread > 0.0 && gap * spread >= away * texel)
        {
            gapSum += gap;
            found += 1.0;
        }
    }

    // No occluder far enough to widen anything: the edge of a contact shadow, or open
    // ground. The smallest disk decides.
    float radiusTexels = kShadowPenumbraMinTexels;
    int taps = 8;
    if (found > 0.0)
    {
        radiusTexels = clamp(gapSum / found * spread / texel, kShadowPenumbraMinTexels, reach);
        taps = radiusTexels > 6.0 ? 32 : 16;
        // The receiver leaves its surface by the radius it is filtered with.
        vec2 wideUv;
        float wideCurrent;
        if (shadowMapPlace(lightMatrix, tile, worldPos, N, L, radiusTexels, vulkanDepth, wideUv, wideCurrent))
        {
            uv = wideUv;
            current = wideCurrent;
        }
    }
    float radius = radiusTexels / texels;
    float sum = 0.0;
    for (int i = 0; i < 32; ++i)
    {
        if (i >= taps)
        {
            break;
        }
        vec2 suv = uv + shadowDiskOffset(i, taps, radius, turn);
        sum += MH_SHADOW_COMPARE(shadowAtlasUv(tile, suv), current);
    }
    lit = sum / float(taps);
    return true;
}
#endif

// One cascade of a directional light. Soft at High quality hardens toward the
// occluder where the parent has the depth for it (MH_SHADOW_PCSS). Otherwise the
// light's own filter.
float sampleShadowSun(mat4 lightMatrix, vec4 tile, vec3 worldPos, vec3 N, vec3 L, float soft, float quality, bool vulkanDepth)
{
#ifdef MH_SHADOW_PCSS
    if (MH_SHADOW_PCSS_ON && soft >= 0.5 && quality >= 1.5)
    {
        float lit;
        if (shadowSunPenumbra(lightMatrix, tile, worldPos, N, L, vulkanDepth, lit))
        {
            return lit;
        }
    }
#endif
    return sampleShadowCascade(lightMatrix, tile, worldPos, N, L, soft, quality, vulkanDepth);
}

// One perspective map. Outside the cone the light is unshadowed, and so is a light
// whose map has no tile.
float spotProjectiveShadow(mat4 spotMatrix, vec4 tile, float soft, float quality, vec3 worldPos, vec3 N, vec3 L, bool vulkanDepth)
{
    float lit = sampleShadowCascade(spotMatrix, tile, worldPos, N, L, soft, quality, vulkanDepth);
    return lit < 0.0 ? 1.0 : lit;
}

// The three cascades of a directional light, maps base, base + 1 and base + 2. Each
// map is solid until its outer ring, which blends into the next map. Outside all
// three the light is unshadowed.
float directionalCascadeShadow(int base, float soft, float quality, vec3 worldPos, vec3 N, vec3 L, bool vulkanDepth)
{
    mat4 closeMatrix = MH_SHADOW_MATRIX(base);
    mat4 midMatrix = MH_SHADOW_MATRIX(base + 1);
    mat4 outerMatrix = MH_SHADOW_MATRIX(base + 2);
    vec4 closeTile = MH_SHADOW_TILE(base);
    vec4 midTile = MH_SHADOW_TILE(base + 1);
    vec4 outerTile = MH_SHADOW_TILE(base + 2);
    float closeLit = sampleShadowSun(closeMatrix, closeTile, worldPos, N, L, soft, quality, vulkanDepth);
    if (closeLit >= 0.0)
    {
        float edge = shadowCascadeEdge(closeMatrix, worldPos);
        if (edge <= 0.85)
        {
            return closeLit;
        }
        float midLit = sampleShadowSun(midMatrix, midTile, worldPos, N, L, soft, quality, vulkanDepth);
        if (midLit < 0.0)
        {
            return closeLit;
        }
        return mix(closeLit, midLit, smoothstep(0.85, 1.0, edge));
    }
    float midLit = sampleShadowSun(midMatrix, midTile, worldPos, N, L, soft, quality, vulkanDepth);
    if (midLit >= 0.0)
    {
        float edge = shadowCascadeEdge(midMatrix, worldPos);
        if (edge <= 0.85)
        {
            return midLit;
        }
        float outerLit = sampleShadowSun(outerMatrix, outerTile, worldPos, N, L, soft, quality, vulkanDepth);
        if (outerLit < 0.0)
        {
            // Without a 256 m cascade (the global shadow quality Low draws two), the
            // shadow fades out over the 64 m one's ring instead of ending at its edge.
            return outerTile.z <= 0.0 ? mix(midLit, 1.0, smoothstep(0.85, 1.0, edge)) : midLit;
        }
        return mix(midLit, outerLit, smoothstep(0.85, 1.0, edge));
    }
    float outerLit = sampleShadowSun(outerMatrix, outerTile, worldPos, N, L, soft, quality, vulkanDepth);
    return outerLit < 0.0 ? 1.0 : outerLit;
}
