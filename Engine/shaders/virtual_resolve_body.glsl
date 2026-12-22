// Virtualized geometry, into the G-buffer: what a pixel is, from the identifier the compute
// rasterizer left it (virtual_raster.comp). Shared by each renderer's virtual_resolve
// fragment shader, which declares the seven buffers (uVertices, uClusters, uLinks,
// uInstances, uVisible, uDepth, uIds), the four samplers of a material, and these three:
//
//   VIRTUAL_SURFACE vec2: what the metallic and the roughness read are multiplied by (a
//                   renderer whose textures hold the material's own numbers gives 1)
//   VIRTUAL_COLOR   vec4: the material's colour
//   VIRTUAL_PARAMS  vec4: x what goes into the albedo's alpha and beside the normal (0:
//                   nothing, 0 and 1; 1: the metallic and roughness maps as they are; 2: the
//                   first, and 1 less the second). y: 1 when the normal map is read. z: the
//                   material this draw is of. w: 1 when the top row of the picture is the
//                   top of the view, -1 when the bottom.
//   VIRTUAL_SIZE    vec4: x, y the picture's size in pixels. z: 1 when the nearest depth is
//                   the largest.
//
// Included after normal_pack.glsl, tangent_normal.glsl, virtual_types.glsl,
// virtual_fetch.glsl and virtual_pack.glsl.

// How much of each corner a point of the picture is, for a triangle in clip space: the
// three numbers that, times the corners, give a point on the ray through it. It holds for
// a triangle with corners behind the eye, where dividing each corner by its w does not.
vec3 virtualCornerShares(mat3 inverseCorners, vec2 view)
{
    vec3 shares = inverseCorners * vec3(view, 1.0);
    return shares / (shares.x + shares.y + shares.z);
}

// False for a pixel this draw has nothing of: no triangle reached it, or one of another
// material did. Otherwise the two colours of the G-buffer and the depth to write.
bool virtualResolve(out vec4 packedAlbedo, out vec4 packedNormal, out float depth)
{
    packedAlbedo = vec4(0.0);
    packedNormal = vec4(0.0);
    depth = 0.0;
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    uint at = uint(pixel.y) * uint(VIRTUAL_SIZE.x) + uint(pixel.x);
    uint depthBits = uDepth.data[at];
    if (depthBits == 0u)
    {
        return false;
    }
    uint id = uIds.data[at] - 1u;
    uint slot = id >> kVirtualTriangleBits;
    uint triangle = id & ((1u << kVirtualTriangleBits) - 1u);
    uint instance = uVisible.data[kVirtualVisibleHeader + slot * 2u];
    VirtualCluster cluster = uClusters.items[uVisible.data[kVirtualVisibleHeader + slot * 2u + 1u]];
    uint material = uInstances.data[virtualInstanceWord(instance, 41u) + cluster.material] & kVirtualMaterialNumber;
    if (material != uint(VIRTUAL_PARAMS.z))
    {
        return false;
    }

    uvec3 corners = virtualTriangle(cluster.vertexOffset, cluster.triangleOffset, triangle);
    mat4 clip = virtualInstanceMatrix(instance, 0u);
    vec4 a = clip * vec4(virtualPosition(corners.x), 1.0);
    vec4 b = clip * vec4(virtualPosition(corners.y), 1.0);
    vec4 c = clip * vec4(virtualPosition(corners.z), 1.0);
    mat3 inverseCorners = inverse(mat3(a.xyw, b.xyw, c.xyw));
    vec2 texel = vec2(2.0 / VIRTUAL_SIZE.x, -2.0 * VIRTUAL_PARAMS.w / VIRTUAL_SIZE.y);
    vec2 view = vec2(gl_FragCoord.x * texel.x - 1.0, VIRTUAL_PARAMS.w + gl_FragCoord.y * texel.y);
    vec3 shares = virtualCornerShares(inverseCorners, view);
    // And at the pixel beside and the pixel below, for the size of the texture here.
    vec3 sharesX = virtualCornerShares(inverseCorners, view + vec2(texel.x, 0.0));
    vec3 sharesY = virtualCornerShares(inverseCorners, view + vec2(0.0, texel.y));

    uint va = corners.x * 12u;
    uint vb = corners.y * 12u;
    uint vc = corners.z * 12u;
    vec2 uvA = vec2(uVertices.data[va + 6u], uVertices.data[va + 7u]);
    vec2 uvB = vec2(uVertices.data[vb + 6u], uVertices.data[vb + 7u]);
    vec2 uvC = vec2(uVertices.data[vc + 6u], uVertices.data[vc + 7u]);
    vec2 uv = uvA * shares.x + uvB * shares.y + uvC * shares.z;
    vec2 uvDx = uvA * sharesX.x + uvB * sharesX.y + uvC * sharesX.z - uv;
    vec2 uvDy = uvA * sharesY.x + uvB * sharesY.y + uvC * sharesY.z - uv;

    vec3 normal =
        vec3(uVertices.data[va + 3u], uVertices.data[va + 4u], uVertices.data[va + 5u]) * shares.x +
        vec3(uVertices.data[vb + 3u], uVertices.data[vb + 4u], uVertices.data[vb + 5u]) * shares.y +
        vec3(uVertices.data[vc + 3u], uVertices.data[vc + 4u], uVertices.data[vc + 5u]) * shares.z;
    vec3 tangent =
        vec3(uVertices.data[va + 8u], uVertices.data[va + 9u], uVertices.data[va + 10u]) * shares.x +
        vec3(uVertices.data[vb + 8u], uVertices.data[vb + 9u], uVertices.data[vb + 10u]) * shares.y +
        vec3(uVertices.data[vc + 8u], uVertices.data[vc + 9u], uVertices.data[vc + 10u]) * shares.z;
    float handed = virtualHanded(corners.x);
    vec3 tint = virtualColor(corners.x) * shares.x + virtualColor(corners.y) * shares.y + virtualColor(corners.z) * shares.z;

    mat3 world = mat3(virtualInstanceMatrix(instance, 16u));
    vec3 N = world * normal;
    float lengthSq = dot(N, N);
    N = lengthSq > 0.0 ? N * inversesqrt(lengthSq) : vec3(0.0, 1.0, 0.0);
    vec3 T = world * tangent;
    T -= N * dot(N, T);

    // The size of the texture here is given, so these may be read past the returns above.
    vec3 albedo = textureGrad(uAlbedo, uv, uvDx, uvDy).rgb * VIRTUAL_COLOR.rgb * tint;
    vec3 mapSample = textureGrad(uNormal, uv, uvDx, uvDy).xyz;
    float metallic = textureGrad(uMetallic, uv, uvDx, uvDy).r * VIRTUAL_SURFACE.x;
    float roughness = textureGrad(uRoughness, uv, uvDx, uvDy).r * VIRTUAL_SURFACE.y;
    if (VIRTUAL_PARAMS.y > 0.5 && dot(T, T) > 1.0e-12)
    {
        T = normalize(T);
        N = mhTangentFrameNormal(mapSample, T, cross(N, T) * handed, N);
    }
    virtualPack(albedo, N, metallic, roughness, VIRTUAL_PARAMS.x, packedAlbedo, packedNormal);
    float stored = uintBitsToFloat(depthBits);
    depth = VIRTUAL_SIZE.z > 0.5 ? stored : 1.0 - stored;
    return true;
}
