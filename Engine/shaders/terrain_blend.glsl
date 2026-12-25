// Height and slope blend of four albedo layers. The caller supplies the
// scalars because OpenGL uses uniforms and Vulkan uses push constants.
// paint is the vertex colour (Terrain::paint): red, green and blue are each 1 less how much
// of the place the first, second and third layer has, and alpha is 1 less how much of it is
// painted, the fourth layer having the rest. With alpha 1 nothing is painted, whatever the
// colour: a mesh that keeps a colour of its own there is drawn by its height and its slope.
// Half way from a painted vertex to one that is not there is half the same paint.
// maxHeight is the height the noise reaches: with none (a flat terrain, whatever was sculpted
// on it) there is no blend by height, and the ground is the first layer's.

vec3 mhSampleTerrainLayer(sampler2D tex, vec3 worldPos, vec3 n, float tiling, float triStrength, float slope)
{
    vec2 uvXZ = worldPos.xz * tiling;
    vec3 cXZ = texture(tex, uvXZ).rgb;
    float t = clamp(triStrength, 0.0, 1.0) * smoothstep(0.35, 0.80, slope);
    if (t < 1e-4)
    {
        return cXZ;
    }
    vec3 an = abs(normalize(n));
    an = pow(an, vec3(4.0));
    float sum = an.x + an.y + an.z;
    an = (sum > 1e-5) ? (an / sum) : vec3(0.0, 1.0, 0.0);
    vec3 cZY = texture(tex, worldPos.zy * tiling).rgb;
    vec3 cXY = texture(tex, worldPos.xy * tiling).rgb;
    vec3 tri = cZY * an.x + cXZ * an.y + cXY * an.z;
    return mix(cXZ, tri, t);
}

vec3 mhTerrainBlend(
    sampler2D grass,
    sampler2D dirt,
    sampler2D rock,
    sampler2D snow,
    vec3 worldPos,
    vec3 n,
    float localY,
    float maxHeight,
    float worldTiling,
    float heightDirtStart,
    float heightRockStart,
    float heightSnowStart,
    float slopeStart,
    float slopeFull,
    float triStrength,
    vec3 colorTint,
    vec4 paint)
{
    float maxH = max(maxHeight, 1e-3);
    float height01 = maxHeight > 0.0 ? clamp(localY / maxH, 0.0, 1.0) : 0.0;
    float slope = 1.0 - clamp(dot(n, vec3(0.0, 1.0, 0.0)), 0.0, 1.0);

    float tiling = max(worldTiling, 1e-4);
    float soft = 0.08;
    float wGrass = 1.0 - smoothstep(heightDirtStart - soft, heightDirtStart + soft, height01);
    float wSnow = smoothstep(heightSnowStart - soft, heightSnowStart + soft, height01);
    float wRock = smoothstep(heightRockStart - soft, heightRockStart + soft, height01) * (1.0 - wSnow);
    float wDirt = max(0.0, 1.0 - wGrass - wRock - wSnow);

    float slopeW = smoothstep(slopeStart, max(slopeFull, slopeStart + 1e-3), slope);
    wRock = max(wRock, slopeW);
    wGrass *= (1.0 - slopeW * 0.85);
    wDirt *= (1.0 - slopeW * 0.50);
    wSnow *= (1.0 - slopeW * 0.35);

    float sum = wGrass + wDirt + wRock + wSnow;
    if (sum < 1e-5)
    {
        wDirt = 1.0;
        sum = 1.0;
    }
    wGrass /= sum;
    wDirt /= sum;
    wRock /= sum;
    wSnow /= sum;

    float painted = clamp(1.0 - paint.a, 0.0, 1.0);
    vec3 named = clamp(vec3(1.0) - paint.rgb, 0.0, 1.0);
    float given = named.x + named.y + named.z;
    named *= min(1.0, painted / max(given, 1e-5));
    vec4 coat = vec4(named, painted - min(given, painted));
    wGrass = wGrass * (1.0 - painted) + coat.x;
    wDirt = wDirt * (1.0 - painted) + coat.y;
    wRock = wRock * (1.0 - painted) + coat.z;
    wSnow = wSnow * (1.0 - painted) + coat.w;

    vec3 c0 = mhSampleTerrainLayer(grass, worldPos, n, tiling, triStrength, slope);
    vec3 c1 = mhSampleTerrainLayer(dirt, worldPos, n, tiling, triStrength, slope);
    vec3 c2 = mhSampleTerrainLayer(rock, worldPos, n, tiling, triStrength, slope);
    vec3 c3 = mhSampleTerrainLayer(snow, worldPos, n, tiling, triStrength, slope);
    return (c0 * wGrass + c1 * wDirt + c2 * wRock + c3 * wSnow) * colorTint;
}
