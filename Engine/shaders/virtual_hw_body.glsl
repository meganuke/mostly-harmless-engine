// Virtualized geometry, the clusters whose triangles are large on the screen, which the
// rasterizer draws straight into the G-buffer. There is no vertex buffer: an instance of the
// draw is a cluster of the second part of the visible list, a vertex is a corner of one of
// its triangles, and both are read from the buffers the compute programs use.
//
// Shared by each renderer's virtual_hw vertex shader, which declares uVertices, uClusters,
// uLinks, uInstances and uVisible, and VIRTUAL_PARAMS (z: the material this draw is of) and
// VIRTUAL_SIZE (w: the word of the visible list where its second part starts). Included
// after virtual_types.glsl and virtual_fetch.glsl.

// Where a vertex of the draw goes, and what it hands down: the texture coordinates, the
// normal in the world, the tangent with the bitangent's sign in w, where it is on the mesh,
// its instance's dissolve (how much, the style, the sweep's bottom and height), and the
// vertex's colour. A vertex of a triangle this draw has nothing of goes outside the view.
vec4 virtualHardwareVertex(
    uint instanceIndex, uint vertexIndex, out vec2 uv, out vec3 normal, out vec4 tangent, out vec3 objectPos, out vec4 dissolve,
    out vec3 tint)
{
    objectPos = vec3(0.0);
    dissolve = vec4(0.0);
    tint = vec3(1.0);
    uv = vec2(0.0);
    normal = vec3(0.0, 1.0, 0.0);
    tangent = vec4(0.0);
    uint entry = uint(VIRTUAL_SIZE.w) + instanceIndex * 2u;
    uint instance = uVisible.data[entry];
    VirtualCluster cluster = uClusters.items[uVisible.data[entry + 1u]];
    uint triangle = vertexIndex / 3u;
    uint material = uInstances.data[virtualInstanceWord(instance, 41u) + cluster.material] & kVirtualMaterialNumber;
    if (triangle >= cluster.triangleCount || material != uint(VIRTUAL_PARAMS.z))
    {
        return vec4(2.0, 2.0, 2.0, 1.0);
    }
    uvec3 corners = virtualTriangle(cluster.vertexOffset, cluster.triangleOffset, triangle);
    uint corner = vertexIndex % 3u;
    uint vertex = corner == 0u ? corners.x : (corner == 1u ? corners.y : corners.z);
    uint at = vertex * 12u;

    mat3 world = mat3(virtualInstanceMatrix(instance, 16u));
    uv = vec2(uVertices.data[at + 6u], uVertices.data[at + 7u]);
    normal = world * vec3(uVertices.data[at + 3u], uVertices.data[at + 4u], uVertices.data[at + 5u]);
    tangent = vec4(world * vec3(uVertices.data[at + 8u], uVertices.data[at + 9u], uVertices.data[at + 10u]), virtualHanded(vertex));
    tint = virtualColor(vertex);
    objectPos = virtualPosition(vertex);
    dissolve = vec4(
        virtualInstanceFloat(instance, 77u), virtualInstanceFloat(instance, 78u), virtualInstanceFloat(instance, 79u),
        virtualInstanceFloat(instance, 80u));
    // The same position the compute rasterizer works out for a cluster drawn beside this one.
    return virtualInstanceMatrix(instance, 0u) * vec4(virtualPosition(vertex), 1.0);
}
