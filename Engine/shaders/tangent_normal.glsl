// Tangent-space normal from a map stored as RGB 0..1. Z is reconstructed.

vec3 mhDecodeTangentNormal(vec3 mapSample)
{
    vec3 tangentNormal = mapSample * 2.0 - 1.0;
    tangentNormal.z = sqrt(max(1.0 - dot(tangentNormal.xy, tangentNormal.xy), 0.0));
    return tangentNormal;
}

vec3 mhTangentFrameNormal(vec3 mapSample, vec3 T, vec3 B, vec3 N)
{
    vec3 tangentNormal = mhDecodeTangentNormal(mapSample);
    mat3 TBN = mat3(normalize(T), normalize(B), normalize(N));
    return normalize(TBN * tangentNormal);
}
