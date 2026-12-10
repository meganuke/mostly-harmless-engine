// Previous clip xy/w to the uv space of uvDepthFromClip. The caller rejects w <= 0.

vec2 motionPrevUv(vec3 clipXyW, int vulkanClip)
{
    vec2 ndc = clipXyW.xy / clipXyW.z;
    if (vulkanClip != 0)
    {
        return vec2(ndc.x * 0.5 + 0.5, (1.0 - ndc.y) * 0.5);
    }
    return ndc * 0.5 + 0.5;
}
