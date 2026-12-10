// Direction, point, or spot. type 1 is directional. type 2 applies the cone.
// spotCos.x is the inner cosine and spotCos.y is the outer cosine.

void mhLightVector(
    int type,
    vec3 lightPos,
    vec3 lightDir,
    float range,
    vec2 spotCos,
    vec3 worldPos,
    out vec3 L,
    out float atten)
{
    atten = 1.0;
    if (type == 1)
    {
        L = normalize(-lightDir);
    }
    else
    {
        vec3 toLight = lightPos - worldPos;
        float dist = length(toLight);
        L = toLight / max(dist, 0.0001);
        float safeRange = max(range, 0.0001);
        atten = clamp(1.0 - dist / safeRange, 0.0, 1.0);
        atten *= atten;
        if (type == 2)
        {
            float cosAngle = dot(-L, normalize(lightDir));
            atten *= smoothstep(spotCos.y, spotCos.x, cosAngle);
        }
    }
}
