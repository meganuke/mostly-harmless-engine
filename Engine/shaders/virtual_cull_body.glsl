// Virtualized geometry, what the cull does with a candidate, a cluster of an instance: for
// virtual_cull.comp, a thread a candidate, and for virtual_walk.comp, which does it itself
// with a cluster its list has no room for. Included after virtual_types.glsl,
// virtual_params.glsl and virtual_pyramid.glsl, with uClusters, uInstances, uVisible,
// uPyramid and uWanted declared.

// A page a view draws of, or would: many threads may say so at once, all the same.
void want(uint word)
{
    uint page = word & kVirtualPageNumber;
    if (page < uint(uVirtual.stream.x))
    {
        uWanted.data[page] = 1u;
    }
}

float instanceFloat(uint instance, uint word)
{
    return uintBitsToFloat(uInstances.data[instance * kVirtualInstanceWords + word]);
}

uint instanceWord(uint instance, uint word)
{
    return uInstances.data[instance * kVirtualInstanceWords + word];
}

// Whether a sphere is behind everything the pyramid has where it lands: its box is taken
// to the picture, and its nearest corner compared with the farthest depth of the few texels
// that cover it, at the level where they are few.
bool hidden(mat4 toClip, vec3 centre, float radius)
{
    int levels = uVirtual.occlusion.z;
    if (levels <= 0)
    {
        return false;
    }
    vec2 size = uVirtual.view.xy;
    vec2 least = vec2(3.0e38);
    vec2 most = vec2(-3.0e38);
    float nearest = 0.0;
    for (int corner = 0; corner < 8; ++corner)
    {
        vec3 offset = vec3((corner & 1) != 0 ? radius : -radius, (corner & 2) != 0 ? radius : -radius, (corner & 4) != 0 ? radius : -radius);
        vec4 clip = toClip * vec4(centre + offset, 1.0);
        if (clip.w < max(uVirtual.view.z, 1.0e-6))
        {
            // The near side cuts it: nothing is in front of all of it.
            return false;
        }
        vec3 point = clip.xyz / clip.w;
        vec2 pixel = (point.xy * vec2(1.0, -uVirtual.view.w) * 0.5 + 0.5) * size;
        least = min(least, pixel);
        most = max(most, pixel);
        nearest = max(nearest, uVirtual.more.z != 0 ? point.z : 1.0 - point.z);
    }
    if (most.x < 0.0 || most.y < 0.0 || least.x >= size.x || least.y >= size.y)
    {
        // Out of the picture: the pyramid says nothing of it.
        return false;
    }
    // A pixel more on every side, for what snapping moves.
    ivec2 first = ivec2(clamp(floor(least) - 1.0, vec2(0.0), size - 1.0));
    ivec2 last = ivec2(clamp(floor(most) + 1.0, vec2(0.0), size - 1.0));
    int span = max(last.x - first.x, last.y - first.y) + 1;
    int level = 0;
    while (level < levels - 1 && (2 << level) < span)
    {
        ++level;
    }
    ivec2 from = first / (2 << level);
    ivec2 to = last / (2 << level);
    if (to.x - from.x > 3 || to.y - from.y > 3)
    {
        // Too large for the coarsest level: seldom hidden, and many texels to read.
        return false;
    }
    ivec2 picture = ivec2(size);
    ivec2 texels = virtualPyramidSize(picture, level);
    int start = virtualPyramidOffset(picture, level);
    uint farthest = 0xFFFFFFFFu;
    for (int y = from.y; y <= to.y; ++y)
    {
        for (int x = from.x; x <= to.x; ++x)
        {
            farthest = min(farthest, uPyramid.data[start + y * texels.x + x]);
        }
    }
    // 0 is a texel with a pixel nothing was drawn at.
    return farthest != 0u && clamp(nearest, 1.0e-30, 1.0) < uintBitsToFloat(farthest);
}

mat4 instanceClip(uint instance)
{
    uint at = instance * kVirtualInstanceWords;
    return mat4(
        uintBitsToFloat(uInstances.data[at]), uintBitsToFloat(uInstances.data[at + 1u]), uintBitsToFloat(uInstances.data[at + 2u]),
        uintBitsToFloat(uInstances.data[at + 3u]), uintBitsToFloat(uInstances.data[at + 4u]), uintBitsToFloat(uInstances.data[at + 5u]),
        uintBitsToFloat(uInstances.data[at + 6u]), uintBitsToFloat(uInstances.data[at + 7u]), uintBitsToFloat(uInstances.data[at + 8u]),
        uintBitsToFloat(uInstances.data[at + 9u]), uintBitsToFloat(uInstances.data[at + 10u]), uintBitsToFloat(uInstances.data[at + 11u]),
        uintBitsToFloat(uInstances.data[at + 12u]), uintBitsToFloat(uInstances.data[at + 13u]), uintBitsToFloat(uInstances.data[at + 14u]),
        uintBitsToFloat(uInstances.data[at + 15u]));
}

// A cluster that is drawn goes into the visible list, in the part its triangles' size says.
void take(uint instance, uint index, vec4 bounds, uint triangleCount, uint material, uint page)
{
    want(page);
    vec3 eye = vec3(instanceFloat(instance, 32u), instanceFloat(instance, 33u), instanceFloat(instance, 34u));
    float nearest = instanceFloat(instance, 36u);
    // How long the sides of its triangles are on the screen, about: its triangles cover a
    // disc of its radius between them. Long ones, and a cluster the near side cuts, go to
    // the rasterizer: in compute a thread would walk every pixel of a large triangle alone.
    float away = distance(bounds.xyz, eye) - bounds.w;
    float side = bounds.w * 2.5 * inversesqrt(float(max(triangleCount, 1u))) * instanceFloat(instance, 42u) / max(away, nearest);
    // So do those a pixel of which may be left out, by its texture or its instance's dissolve.
    bool clips = (instanceWord(instance, 76u) & 1u) != 0u ||
                 (uInstances.data[instanceWord(instance, 41u) + material] & kVirtualMaterialCuts) != 0u;
    bool large = uVirtual.split.x > 0 && (clips || side > float(uVirtual.split.x) || away < nearest);
    if (!large && uVirtual.occlusion.x == 2)
    {
        // The second phase's have their own places, at the end of the first part.
        uint place = atomicAdd(uVisible.data[kVirtualSecondCount], 1u);
        if (place < uint(uVirtual.split.w))
        {
            uint at = kVirtualVisibleHeader + (uint(uVirtual.counts.z - uVirtual.split.w) + place) * 2u;
            uVisible.data[at] = instance;
            uVisible.data[at + 1u] = index;
            return;
        }
        // No room there (the view changed all at once): the rasterizer draws it.
        atomicAdd(uVisible.data[kVirtualSecondCount], 0xFFFFFFFFu);
        large = uVirtual.split.x > 0;
        if (!large)
        {
            return;
        }
    }
    if (large)
    {
        uint place = atomicAdd(uVisible.data[kVirtualHardwareCount], 1u);
        if (place >= uint(uVirtual.more.w))
        {
            // No room: the count goes back, so the draw never reads past the list.
            atomicAdd(uVisible.data[kVirtualHardwareCount], 0xFFFFFFFFu);
            return;
        }
        uint at = kVirtualVisibleHeader + (uint(uVirtual.counts.z) + place) * 2u;
        uVisible.data[at] = instance;
        uVisible.data[at + 1u] = index;
        return;
    }

    uint firstRoom = uint(uVirtual.counts.z - uVirtual.split.w);
    uint slot = atomicAdd(uVisible.data[0], 1u);
    if (slot < firstRoom)
    {
        uVisible.data[kVirtualVisibleHeader + slot * 2u] = instance;
        uVisible.data[kVirtualVisibleHeader + slot * 2u + 1u] = index;
    }
}

// Where the clusters set aside start in the visible list.
uint asideFirst()
{
    return kVirtualVisibleHeader + (uint(uVirtual.counts.z) + uint(uVirtual.more.w)) * 2u;
}

// The first phase's work on a candidate: taken when its own error is seen small enough and
// its parent's is not, and its sphere touches the view; set aside when it was behind the
// last frame's depths.
void virtualCullCandidate(uint instance, uint index)
{
    VirtualCluster cluster = uClusters.items[index];

    vec3 eye = vec3(instanceFloat(instance, 32u), instanceFloat(instance, 33u), instanceFloat(instance, 34u));
    float scale = instanceFloat(instance, 35u);
    float nearest = instanceFloat(instance, 36u);
    // Fine enough itself, with its coarser form too coarse: the one to draw. Or it stands in
    // for finer clusters that are not here.
    bool fine = virtualSeen(cluster.lodBounds, cluster.lodError, eye, scale, nearest) <= 1.0;
    bool here = (cluster.page & kVirtualPageAway) == 0u;
    bool standsIn = here && (cluster.page & kVirtualSourceAway) != 0u;
    if (virtualSeen(cluster.parentBounds, cluster.parentError, eye, scale, nearest) <= 1.0 || !(fine || standsIn))
    {
        return;
    }

    uint at = instance * kVirtualInstanceWords + 16u;
    vec3 centre =
        vec3(uintBitsToFloat(uInstances.data[at]), uintBitsToFloat(uInstances.data[at + 1u]), uintBitsToFloat(uInstances.data[at + 2u])) *
            cluster.bounds.x +
        vec3(uintBitsToFloat(uInstances.data[at + 4u]), uintBitsToFloat(uInstances.data[at + 5u]), uintBitsToFloat(uInstances.data[at + 6u])) *
            cluster.bounds.y +
        vec3(uintBitsToFloat(uInstances.data[at + 8u]), uintBitsToFloat(uInstances.data[at + 9u]), uintBitsToFloat(uInstances.data[at + 10u])) *
            cluster.bounds.z +
        vec3(uintBitsToFloat(uInstances.data[at + 12u]), uintBitsToFloat(uInstances.data[at + 13u]), uintBitsToFloat(uInstances.data[at + 14u]));
    float radius = cluster.bounds.w * instanceFloat(instance, 37u);
    for (int plane = 0; plane < 5; ++plane)
    {
        if (dot(uVirtual.planes[plane].xyz, centre) + uVirtual.planes[plane].w < -radius)
        {
            return;
        }
    }

    if (!here)
    {
        // It would be drawn: its page is asked for, unless it was behind the last frame's depths.
        if (uVirtual.occlusion.x != 1 || !hidden(uVirtual.last, centre, radius))
        {
            want(cluster.page);
        }
        return;
    }
    if (uVirtual.occlusion.x == 1 && hidden(uVirtual.last, centre, radius))
    {
        uint place = atomicAdd(uVisible.data[kVirtualAsideCount], 1u);
        if (place < uint(uVirtual.occlusion.y))
        {
            uVisible.data[asideFirst() + place * 2u] = instance;
            uVisible.data[asideFirst() + place * 2u + 1u] = index;
            return;
        }
        // No room to set it aside: it is drawn.
        atomicAdd(uVisible.data[kVirtualAsideCount], 0xFFFFFFFFu);
    }
    take(instance, index, cluster.bounds, cluster.triangleCount, cluster.material, cluster.page);
}
