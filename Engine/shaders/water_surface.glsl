// Refracted water. sceneColor is already HDR. authored is the 0..1 picker color.
// ySign is +1 where frag Uv Y grows upward and -1 where it grows downward.

vec2 mhWaterUv(vec3 objectPos, vec2 fragUv, float time, float ySign)
{
    float wave = sin(objectPos.x * 1.7 + time * 1.3) * cos(objectPos.z * 1.3 - time * 0.9);
    float crossWave = cos(objectPos.z * 1.1 + time * 0.8);
    return clamp(fragUv + vec2(wave, ySign * crossWave) * 0.012, vec2(0.0), vec2(1.0));
}

vec3 mhWaterNormal(vec3 worldNormal, vec3 objectPos, float time)
{
    float wave = sin(objectPos.x * 1.7 + time * 1.3) * cos(objectPos.z * 1.3 - time * 0.9);
    vec3 n = worldNormal;
    n.x += wave * 0.35;
    n.z += cos(objectPos.x * 0.9 - time * 1.1) * 0.35;
    float len2 = dot(n, n);
    return len2 > 1.0e-8 ? n * inversesqrt(len2) : vec3(0.0, 1.0, 0.0);
}

vec3 mhWaterColor(vec3 worldNormal, vec3 worldPos, vec3 objectPos, vec3 authored, vec3 cameraPos, vec3 sceneColor, float time)
{
    vec3 n = mhWaterNormal(worldNormal, objectPos, time);
    vec3 view = cameraPos - worldPos;
    float viewLen2 = dot(view, view);
    vec3 v = viewLen2 > 1.0e-8 ? view * inversesqrt(viewLen2) : vec3(0.0, 0.0, 1.0);
    float fresnel = pow(1.0 - clamp(dot(n, v), 0.0, 1.0), 4.0);
    vec3 tint = clamp(authored, 0.0, 1.0);
    vec3 body = sceneColor * mix(vec3(1.0), tint, 0.55);
    vec3 edge = gtTonemapInverse(tint);
    return mix(body, edge, fresnel);
}
