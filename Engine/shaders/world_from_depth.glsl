// OpenGL reconstructs clip z from a 0..1 depth sample.
vec3 mhWorldFromDepthGl(vec2 uv, float depth, mat4 invViewProj)
{
    float clipZ = depth * 2.0 - 1.0;
    vec4 world = invViewProj * vec4(uv * 2.0 - 1.0, clipZ, 1.0);
    return world.xyz / world.w;
}

// Vulkan passes the depth sample through and flips v in ndc.
vec3 mhWorldFromDepthVk(vec2 uv, float depth, mat4 invViewProj)
{
    vec2 ndc = vec2(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0);
    vec4 world = invViewProj * vec4(ndc, depth, 1.0);
    return world.xyz / world.w;
}
