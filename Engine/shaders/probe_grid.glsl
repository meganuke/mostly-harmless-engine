// Second indirect layer. Eight diffuse probes on a fixed 2x2x2 world grid.
// Static and dynamic objects share these values. They do not change per frame.
// Screen-space color is not this layer.

const vec3 kProbeMin = vec3(-32.0, 0.0, -32.0);
const vec3 kProbeMax = vec3(32.0, 16.0, 32.0);

// Index is x + 2*z + 4*y. y = 0 is the ground layer, y = 1 is the sky layer.
const vec3 kProbeGrid[8] = vec3[](
    vec3(0.040, 0.030, 0.020),
    vec3(0.040, 0.030, 0.020),
    vec3(0.040, 0.030, 0.020),
    vec3(0.040, 0.030, 0.020),
    vec3(0.015, 0.020, 0.040),
    vec3(0.015, 0.020, 0.040),
    vec3(0.015, 0.020, 0.040),
    vec3(0.015, 0.020, 0.040));

vec3 bakedProbe(vec3 worldPos)
{
    vec3 size = kProbeMax - kProbeMin;
    vec3 q = (worldPos - kProbeMin) / size;
    vec3 t = clamp(q, 0.0, 1.0);
    vec3 ground = mix(mix(kProbeGrid[0], kProbeGrid[1], t.x), mix(kProbeGrid[2], kProbeGrid[3], t.x), t.z);
    vec3 sky = mix(mix(kProbeGrid[4], kProbeGrid[5], t.x), mix(kProbeGrid[6], kProbeGrid[7], t.x), t.z);
    vec2 edge = abs(q.xz - vec2(0.5));
    float outXZ = max(edge.x, edge.y) - 0.5;
    float keep = 1.0 - smoothstep(0.0, 0.5, max(outXZ, 0.0));
    return mix(ground, sky, t.y) * keep;
}
