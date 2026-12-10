// Object-space clip. 0 keeps every pixel. 1 discards every pixel.
// The hash sticks to the skinned vertex position, so the holes move with the mesh.
// Style 0 is the fine hash. Style 1 and 2 share one value per block.
// Style 1 draws the edge color on that block. Style 3 rises from the bottom
// of the mesh bounds to the top and draws the same band on the way up.
// Style 4 is smooth value noise, so the holes are soft islands, with that band.

const float kDissolveEdgeCells = 2.5;
const float kDissolveNoiseCells = 3.0;
const float kDissolveEdgeWidth = 0.18;

float mhDissolveHash(vec3 p)
{
    p = fract(p * vec3(13.17, 17.13, 19.19));
    p += dot(p, p.yxz + 19.19);
    return fract((p.x + p.y) * p.z);
}

float mhDissolveNoise(vec3 objectPos, float style)
{
    if (style >= 0.5)
    {
        return mhDissolveHash(floor(objectPos * kDissolveEdgeCells));
    }
    return mhDissolveHash(objectPos);
}

float mhDissolveUp(vec3 objectPos, float minY, float height)
{
    return clamp((objectPos.y - minY) / max(height, 1.0e-4), 0.0, 1.0);
}

float mhDissolveSmooth(vec3 objectPos)
{
    vec3 p = objectPos * kDissolveNoiseCells;
    vec3 i = floor(p);
    vec3 f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float n000 = mhDissolveHash(i);
    float n100 = mhDissolveHash(i + vec3(1.0, 0.0, 0.0));
    float n010 = mhDissolveHash(i + vec3(0.0, 1.0, 0.0));
    float n110 = mhDissolveHash(i + vec3(1.0, 1.0, 0.0));
    float n001 = mhDissolveHash(i + vec3(0.0, 0.0, 1.0));
    float n101 = mhDissolveHash(i + vec3(1.0, 0.0, 1.0));
    float n011 = mhDissolveHash(i + vec3(0.0, 1.0, 1.0));
    float n111 = mhDissolveHash(i + vec3(1.0, 1.0, 1.0));
    float x00 = mix(n000, n100, f.x);
    float x10 = mix(n010, n110, f.x);
    float x01 = mix(n001, n101, f.x);
    float x11 = mix(n011, n111, f.x);
    return mix(mix(x00, x10, f.y), mix(x01, x11, f.y), f.z);
}

float mhDissolveField(vec3 objectPos, float style, float minY, float height)
{
    if (style >= 3.5)
    {
        return mhDissolveSmooth(objectPos);
    }
    if (style >= 2.5)
    {
        return mhDissolveUp(objectPos, minY, height);
    }
    return mhDissolveNoise(objectPos, style);
}

void mhDissolveClip(vec3 objectPos, float amount, float style, float minY, float height)
{
    if (amount <= 0.0)
    {
        return;
    }
    float noise = mhDissolveField(objectPos, style, minY, height);
    if (amount >= 1.0 || noise < amount)
    {
        discard;
    }
}

bool mhDissolveEdge(vec3 objectPos, float amount, float style, float minY, float height)
{
    if (amount <= 0.0 || amount >= 1.0)
    {
        return false;
    }
    float noise = mhDissolveField(objectPos, style, minY, height);
    return noise >= amount && noise < amount + kDissolveEdgeWidth;
}
