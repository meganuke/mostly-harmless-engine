// Point-light percentage-closer shadow. The six faces of the light's cube are six
// tiles of the shadow atlas, maps base to base + 5 in the order +X, -X, +Y, -Y, +Z, -Z
// (directional_cascade.glsl says what a tile and a map are; include it first). A tap
// picks the face its direction points into and goes through that face's matrix, so
// it lands where the face was drawn. The faces are drawn a little wider than a
// quarter turn, so a tap at the edge of one still reads texels of its own tile.
//
// The stored depth is the distance to the light over its range, which the point
// shadow pass writes, so the compare does not depend on the face.
// soft < 0.5 is one tap. quality < 0.5 is 4 taps, quality < 1.5 is 4 taps a little
// wider, and otherwise 8.
//
// The bias follows the slope of the receiver. The receiver moves a texel and a half of
// the face toward the light, and as much along its normal as the surface turns away from
// the light, as shadowMapPlace moves it for the other lights; the texel is the face's
// width at the receiver. The point map is written by its fragment shader, so it has no
// raster slope bias of its own. The soft taps then each compare the depth the receiver's
// own plane has along their direction, so on a slope the disk does not read the surface
// itself as an occluder. With no tap behind the surface, the taps turn with the pixel as
// the disk of the other lights does (shadowPixelTurn): the steps a few taps leave across
// the edge come out as a fine grain, which TAA averages away.

// The tangent of half the angle a face is drawn with: kShadowAtlasCubeFovDegrees, 92.
const float kShadowCubeTan = 1.0355303;
// The point bias in texels of the face: toward the light, and along the normal on a
// slope, on top of the filter radius. A little more than the cascades' one texel: their
// map carries the raster slope bias as well, and this one does not.
const float kShadowCubeDepthBiasTexels = 1.5;
const float kShadowCubeNormalBiasTexels = 1.5;
// The tangent of the slope a soft tap lets a neighbouring face rise toward the light over
// the receiver's plane, about 14 degrees: the ground's facets meet at less than that, and
// without it each valley between two of them shows as a thin dotted line.
const float kShadowCubeCreaseSlope = 0.25;

// One compare, toward lightPos + dir. Lit when the face has no tile.
float mhCubeTap(vec3 lightPos, vec3 dir, float compare, int base)
{
    vec3 a = abs(dir);
    int face = a.x >= a.y && a.x >= a.z
        ? (dir.x >= 0.0 ? 0 : 1)
        : (a.y >= a.z ? (dir.y >= 0.0 ? 2 : 3) : (dir.z >= 0.0 ? 4 : 5));
    vec4 tile = MH_SHADOW_TILE(base + face);
    if (tile.z <= 0.0)
    {
        return 1.0;
    }
    vec4 clip = MH_SHADOW_MATRIX(base + face) * vec4(lightPos + dir, 1.0);
    if (clip.w <= 0.0)
    {
        return 1.0;
    }
    vec2 uv = clip.xy / clip.w * 0.5 + 0.5;
    return MH_SHADOW_COMPARE(shadowAtlasUv(tile, uv), compare);
}

// World width of a texel of a face at dir from the light: the face spans
// 2 * kShadowCubeTan of the distance along its own axis, over its texels.
float mhCubeTexelWorld(vec3 dir, float faceTexels)
{
    vec3 a = abs(dir);
    return 2.0 * kShadowCubeTan * max(max(a.x, a.y), a.z) / max(faceTexels, 1.0);
}

float mhCubeShadow(
    vec3 worldPos,
    vec3 N,
    vec3 L,
    vec3 lightPos,
    float lightRange,
    float soft,
    float quality,
    int base)
{
    float far = max(lightRange, 0.001);
    if (length(worldPos - lightPos) >= far)
    {
        return 1.0;
    }

    int tapCount = 1;
    float radiusFraction = 0.0;
    if (soft >= 0.5)
    {
        // The filter's radius is a fraction of the distance to the light, wider toward
        // the far end of the range.
        float current = length(worldPos - lightPos) / far;
        tapCount = quality < 1.5 ? 4 : 8;
        radiusFraction = (quality < 0.5 ? 0.004 : (quality < 1.5 ? 0.006 : 0.008)) * (1.0 + current);
    }

    // The receiver leaves its surface by texels of the face, as shadowMapPlace moves it for
    // the other lights. The filter radius needs no room here: each tap compares the
    // receiver's own plane (below).
    float faceTexels = shadowTileTexels(MH_SHADOW_TILE(base));
    float texel = mhCubeTexelWorld(worldPos - lightPos, faceTexels);
    float slope = 1.0 - clamp(dot(N, L), 0.0, 1.0);
    vec3 biased = worldPos
        + N * (texel * kShadowCubeNormalBiasTexels * slope)
        + L * (texel * kShadowCubeDepthBiasTexels);
    vec3 dir = biased - lightPos;
    float dist = length(dir);
    float current = dist / far;
    if (tapCount <= 1)
    {
        return mhCubeTap(lightPos, dir, current, base);
    }

    // A disk across the direction to the light, turned by the pixel. Each tap compares the
    // depth the receiver's own plane has along its direction: on a slope the surface itself
    // is nearer the light on one side of the disk and farther on the other, by up to the
    // radius times the tangent of the angle the light meets it at, and a single compare
    // depth would take the near side for an occluder.
    vec3 axis = dir / max(dist, 0.000001);
    vec3 helper = abs(axis.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
    vec3 side = normalize(cross(axis, helper));
    vec3 up = cross(axis, side);
    float turn = shadowPixelTurn();
    float reach = radiusFraction * dist;
    float facing = dot(dir, N);
    float lit = 0.0;
    for (int t = 0; t < 8; ++t)
    {
        if (t >= tapCount)
        {
            break;
        }
        vec2 offset = shadowDiskOffset(t, tapCount, reach, turn);
        vec3 tapDir = dir + side * offset.x + up * offset.y;
        float compare = current;
        float tapFacing = dot(tapDir, N);
        if (facing < 0.0 && tapFacing < 0.0)
        {
            // Where the ray along tapDir meets the plane through the receiver, less what a
            // neighbouring face may rise over it there: where two faces meet in a valley,
            // the taps of a pixel on one reach the other.
            float along = clamp(facing / tapFacing, 0.5, 2.0);
            compare = (along * length(tapDir) - kShadowCubeCreaseSlope * length(offset)) / far;
        }
        lit += mhCubeTap(lightPos, tapDir, compare, base);
    }
    return lit / float(tapCount);
}
