// Virtualized geometry, motion vectors: where a pixel of an instance that moved was in the
// frame a history holds, as the motion pass stores it for a mesh (motion.frag): the uv it had
// in the frame the anti-aliasing blends with in red and green, and in the frame shown last,
// which the motion blur streaks from, in blue and alpha. -1 where the instance did not move
// since: the camera's own motion places those pixels.
//
// Two draws use it, over the depth the G-buffer kept: a triangle over the picture for the
// pixels the compute programs rasterized (VIRTUAL_MOTION_PIXELS), and the clusters the
// rasterizer drew, drawn again (VIRTUAL_MOTION_VERTICES). The shader declares the buffers it
// reads and these:
//
//   VIRTUAL_PARAMS         vec4: w, 1 when the top row of the picture is the top of the view;
//                          x, for the clusters' draw, kVirtualDrawOneSided or
//                          kVirtualDrawTwoSided when it is of the materials of one kind
//                          (virtual_types.glsl), and 0 when of every material
//   VIRTUAL_SIZE           vec4: x, y the picture's size; z, 1 when the nearest depth is the
//                          largest; w, the word of the visible list where its second part starts
//   VIRTUAL_MOTION_VULKAN  1 when a uv's v runs down from the top of clip space (motion_uv.glsl)
//
// Included after motion_uv.glsl, and for the two draws virtual_types.glsl and virtual_fetch.glsl.

// moved: the instance's word 43. history and shutter: the clip x, y and w it had then.
vec4 virtualPreviousUv(uint moved, vec3 history, vec3 shutter)
{
    vec4 previous = vec4(-1.0);
    if ((moved & 1u) != 0u && history.z > 0.0001)
    {
        previous.xy = motionPrevUv(history, VIRTUAL_MOTION_VULKAN);
    }
    if ((moved & 2u) != 0u && shutter.z > 0.0001)
    {
        previous.zw = motionPrevUv(shutter, VIRTUAL_MOTION_VULKAN);
    }
    return previous;
}

#ifdef VIRTUAL_MOTION_PIXELS
// False for a pixel with nothing to write: no triangle reached it, or its instance did not
// move. Otherwise what to write, and the depth the pixel has in the G-buffer if it is seen.
bool virtualMotionPixel(out vec4 previous, out float depth)
{
    previous = vec4(-1.0);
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
    uint moved = virtualInstanceWord(instance, 43u);
    if (moved == 0u)
    {
        return false;
    }
    VirtualCluster cluster = uClusters.items[uVisible.data[kVirtualVisibleHeader + slot * 2u + 1u]];
    uvec3 corners = virtualTriangle(cluster.vertexOffset, cluster.triangleOffset, triangle);
    vec3 pa = virtualPosition(corners.x);
    vec3 pb = virtualPosition(corners.y);
    vec3 pc = virtualPosition(corners.z);
    mat4 clip = virtualInstanceMatrix(instance, 0u);
    vec4 a = clip * vec4(pa, 1.0);
    vec4 b = clip * vec4(pb, 1.0);
    vec4 c = clip * vec4(pc, 1.0);
    // How much of each corner the pixel is (virtual_resolve_body.glsl), and so where on the
    // mesh it is.
    vec2 texel = vec2(2.0 / VIRTUAL_SIZE.x, -2.0 * VIRTUAL_PARAMS.w / VIRTUAL_SIZE.y);
    vec2 view = vec2(gl_FragCoord.x * texel.x - 1.0, VIRTUAL_PARAMS.w + gl_FragCoord.y * texel.y);
    vec3 shares = inverse(mat3(a.xyw, b.xyw, c.xyw)) * vec3(view, 1.0);
    shares /= shares.x + shares.y + shares.z;
    vec4 local = vec4(pa * shares.x + pb * shares.y + pc * shares.z, 1.0);
    vec4 history = virtualInstanceMatrix(instance, 44u) * local;
    vec4 shutter = virtualInstanceMatrix(instance, 60u) * local;
    previous = virtualPreviousUv(moved, history.xyw, shutter.xyw);
    float stored = uintBitsToFloat(depthBits);
    depth = VIRTUAL_SIZE.z > 0.5 ? stored : 1.0 - stored;
    return true;
}
#endif

#ifdef VIRTUAL_MOTION_VERTICES
// A vertex of the rasterizer's part, placed as virtual_hw_body.glsl places it, whatever its
// material, with where it was. A vertex of an instance that did not move goes outside the view.
vec4 virtualMotionVertex(uint instanceIndex, uint vertexIndex, out vec3 history, out vec3 shutter, out float moved)
{
    history = vec3(0.0);
    shutter = vec3(0.0);
    moved = 0.0;
    uint entry = uint(VIRTUAL_SIZE.w) + instanceIndex * 2u;
    uint instance = uVisible.data[entry];
    VirtualCluster cluster = uClusters.items[uVisible.data[entry + 1u]];
    uint triangle = vertexIndex / 3u;
    uint flags = virtualInstanceWord(instance, 43u);
    if (triangle >= cluster.triangleCount || flags == 0u || !virtualDrawTakes(uint(VIRTUAL_PARAMS.x), instance, cluster.material))
    {
        return vec4(2.0, 2.0, 2.0, 1.0);
    }
    uvec3 corners = virtualTriangle(cluster.vertexOffset, cluster.triangleOffset, triangle);
    uint corner = vertexIndex % 3u;
    uint vertex = corner == 0u ? corners.x : (corner == 1u ? corners.y : corners.z);
    vec4 local = vec4(virtualPosition(vertex), 1.0);
    history = (virtualInstanceMatrix(instance, 44u) * local).xyw;
    shutter = (virtualInstanceMatrix(instance, 60u) * local).xyw;
    moved = float(flags);
    // The expression of virtual_hw_body.glsl, so the depth is the one the G-buffer kept.
    return virtualInstanceMatrix(instance, 0u) * vec4(virtualPosition(vertex), 1.0);
}
#endif