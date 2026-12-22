// Virtualized geometry drawn again over its own depth, by the passes that come after the
// G-buffer: the highlight and the edge of a dissolve over the lit picture, and the outline's
// mask. Only instances with one of those are drawn, and the rasterizer draws every cluster of
// them (virtual_types.glsl, word 76), so this is one draw of its part of the visible list.
//
// VIRTUAL_PARAMS.x is the flags the draw is of: 10 for the highlight and the edge together,
// 4 for the outline's mask. An instance with none of them is left out.

#ifdef VIRTUAL_OVERLAY_VERTICES
// Included after virtual_types.glsl and virtual_fetch.glsl, the five buffers and
// VIRTUAL_PARAMS and VIRTUAL_SIZE declared. Places a vertex as virtual_hw_body.glsl does and
// hands down where it is on the mesh, its instance's dissolve, the normal and the way to the
// eye in the world, the colour (the highlight's, or the outline's for the mask), the edge's
// colour with 1 in w when the dissolve has one, and what the draw is of.
vec4 virtualOverlayVertex(
    uint instanceIndex, uint vertexIndex, out vec3 objectPos, out vec4 dissolve, out vec3 normal, out vec3 toEye, out vec3 tint,
    out vec4 edge, out float what)
{
    objectPos = vec3(0.0);
    dissolve = vec4(0.0);
    normal = vec3(0.0, 1.0, 0.0);
    toEye = vec3(0.0, 1.0, 0.0);
    tint = vec3(0.0);
    edge = vec4(0.0);
    what = VIRTUAL_PARAMS.x;
    uint entry = uint(VIRTUAL_SIZE.w) + instanceIndex * 2u;
    uint instance = uVisible.data[entry];
    VirtualCluster cluster = uClusters.items[uVisible.data[entry + 1u]];
    uint triangle = vertexIndex / 3u;
    uint flags = virtualInstanceWord(instance, 76u);
    if (triangle >= cluster.triangleCount || (flags & uint(VIRTUAL_PARAMS.x)) == 0u)
    {
        return vec4(2.0, 2.0, 2.0, 1.0);
    }
    uvec3 corners = virtualTriangle(cluster.vertexOffset, cluster.triangleOffset, triangle);
    uint corner = vertexIndex % 3u;
    uint vertex = corner == 0u ? corners.x : (corner == 1u ? corners.y : corners.z);
    uint at = vertex * 12u;
    mat4 world = virtualInstanceMatrix(instance, 16u);
    objectPos = virtualPosition(vertex);
    dissolve = vec4(
        virtualInstanceFloat(instance, 77u), virtualInstanceFloat(instance, 78u), virtualInstanceFloat(instance, 79u),
        virtualInstanceFloat(instance, 80u));
    normal = mat3(world) * vec3(uVertices.data[at + 3u], uVertices.data[at + 4u], uVertices.data[at + 5u]);
    vec3 eye = vec3(virtualInstanceFloat(instance, 32u), virtualInstanceFloat(instance, 33u), virtualInstanceFloat(instance, 34u));
    toEye = mat3(world) * (eye - objectPos);
    if (VIRTUAL_PARAMS.x < 5.0)
    {
        tint = vec3(virtualInstanceFloat(instance, 87u), virtualInstanceFloat(instance, 88u), virtualInstanceFloat(instance, 89u));
    }
    else
    {
        if ((flags & 2u) != 0u)
        {
            tint = vec3(virtualInstanceFloat(instance, 84u), virtualInstanceFloat(instance, 85u), virtualInstanceFloat(instance, 86u));
        }
        if ((flags & 8u) != 0u)
        {
            edge = vec4(virtualInstanceFloat(instance, 81u), virtualInstanceFloat(instance, 82u), virtualInstanceFloat(instance, 83u), 1.0);
        }
    }
    // The expression of virtual_hw_body.glsl, so the depth is the one the G-buffer kept.
    vec4 clip = virtualInstanceMatrix(instance, 0u) * vec4(virtualPosition(vertex), 1.0);
    // The outline's mask is drawn without the frame's jitter, which VIRTUAL_PARAMS.yz then
    // holds (0 for the other draw and where a renderer keeps it): the ring is drawn on the
    // resolved picture, where the jitter has averaged out.
    clip.xy -= VIRTUAL_PARAMS.yz * clip.w;
    return clip;
}
#endif

#ifdef VIRTUAL_OVERLAY_PIXELS
// Included after dissolve.glsl. The colour of a pixel: the outline's for the mask; otherwise
// the highlight, a rim toward the silhouette as highlight.frag draws a mesh's, plus the edge
// of the dissolve where the pixel is on it, as dissolve_edge.frag does.
vec4 virtualOverlayPixel(vec3 objectPos, vec4 dissolve, vec3 normal, vec3 toEye, vec3 tint, vec4 edge, float what)
{
    mhDissolveClip(objectPos, dissolve.x, dissolve.y, dissolve.z, dissolve.w);
    if (what < 5.0)
    {
        return vec4(tint, 1.0);
    }
    float facing = clamp(dot(normalize(normal), normalize(toEye)), 0.0, 1.0);
    vec3 colour = tint * pow(1.0 - facing, 5.0);
    if (edge.w > 0.5 && mhDissolveEdge(objectPos, dissolve.x, dissolve.y, dissolve.z, dissolve.w))
    {
        colour += edge.rgb;
    }
    return vec4(colour, 1.0);
}
#endif
