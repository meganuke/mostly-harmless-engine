// Virtualized geometry, the fragment of a cluster the rasterizer draws (virtual_hw_body.glsl):
// the same G-buffer virtual_resolve_body.glsl makes of the others. Shared by each renderer's
// virtual_hw fragment shader, which declares the four samplers of a material, VIRTUAL_COLOR
// (its alpha is the material's cutoff, 0 for one that cuts nothing out), VIRTUAL_PARAMS and
// VIRTUAL_SURFACE (virtual_resolve_body.glsl).
// Included after normal_pack.glsl, tangent_normal.glsl, virtual_pack.glsl and dissolve.glsl.
// A pixel the dissolve or the texture's alpha leaves out is discarded, after every texture
// is read.

void virtualHardwareSurface(
    vec2 uv, vec3 normal, vec4 tangent, vec3 objectPos, vec4 dissolve, out vec4 packedAlbedo, out vec4 packedNormal)
{
    vec4 albedoSample = texture(uAlbedo, uv);
    vec3 albedo = albedoSample.rgb * VIRTUAL_COLOR.rgb;
    vec3 mapSample = texture(uNormal, uv).xyz;
    float metallic = texture(uMetallic, uv).r * VIRTUAL_SURFACE.x;
    float roughness = texture(uRoughness, uv).r * VIRTUAL_SURFACE.y;
    mhDissolveClip(objectPos, dissolve.x, dissolve.y, dissolve.z, dissolve.w);
    if (albedoSample.a < VIRTUAL_COLOR.a)
    {
        discard;
    }

    vec3 N = normal;
    float lengthSq = dot(N, N);
    N = lengthSq > 0.0 ? N * inversesqrt(lengthSq) : vec3(0.0, 1.0, 0.0);
    vec3 T = tangent.xyz - N * dot(N, tangent.xyz);
    if (VIRTUAL_PARAMS.y > 0.5 && dot(T, T) > 1.0e-12)
    {
        T = normalize(T);
        N = mhTangentFrameNormal(mapSample, T, cross(N, T) * tangent.w, N);
    }
    virtualPack(albedo, N, metallic, roughness, VIRTUAL_PARAMS.x, packedAlbedo, packedNormal);
}
