// Virtualized geometry: what its fragment shaders put into the G-buffer's two colours.
// Included after normal_pack.glsl.

// What goes into the albedo's alpha and beside the normal, by the style's G-buffer shader.
void virtualPack(vec3 albedo, vec3 N, float metallic, float roughness, float mode, out vec4 packedAlbedo, out vec4 packedNormal)
{
    float alpha = 0.0;
    float extra = 1.0;
    if (mode > 1.5)
    {
        alpha = metallic;
        extra = 1.0 - roughness;
    }
    else if (mode > 0.5)
    {
        alpha = metallic;
        extra = roughness;
    }
    packedAlbedo = vec4(albedo, alpha);
    packedNormal = packNormal(N, extra);
}
