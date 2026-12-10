// G-buffer normal target is R11G11B10F. xy is an octahedral unit normal in 0..1.
// z holds a scalar: roughness, ink, outline, or 1-rim.

vec2 octahedralEncode(vec3 n)
{
    float sum = abs(n.x) + abs(n.y) + abs(n.z);
    if (sum > 0.0)
    {
        n /= sum;
    }
    if (n.z < 0.0)
    {
        vec2 signs = vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * signs;
    }
    return clamp(n.xy * 0.5 + 0.5, 0.0, 1.0);
}

vec3 octahedralDecode(vec2 encoded)
{
    vec2 e = encoded * 2.0 - 1.0;
    vec3 n = vec3(e.x, e.y, 1.0 - abs(e.x) - abs(e.y));
    if (n.z < 0.0)
    {
        vec2 signs = vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
        n.xy = (1.0 - abs(n.yx)) * signs;
    }
    float lengthSq = dot(n, n);
    if (lengthSq > 0.0)
    {
        n *= inversesqrt(lengthSq);
    }
    return n;
}

vec4 packNormal(vec3 n, float extra)
{
    return vec4(octahedralEncode(n), clamp(extra, 0.0, 1.0), 1.0);
}

vec3 unpackNormal(vec4 stored)
{
    return octahedralDecode(stored.xy);
}

float unpackNormalExtra(vec4 stored)
{
    return stored.z;
}
