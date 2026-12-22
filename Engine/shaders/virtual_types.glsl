// Virtualized geometry (VirtualGeometryPass.h): what its programs share, before their buffers
// are declared. A view takes, of every virtual mesh, the clusters at the detail it needs
// (virtual_cull.comp), draws their triangles into a buffer of depths and then into one of
// identifiers (virtual_raster.comp), and a screen pass makes the G-buffer of what the
// identifiers name (virtual_resolve.frag). The cull is in two phases, with a pyramid made of
// the depths between them (virtual_pyramid.comp), so clusters behind others are not drawn.

// A cluster as VirtualMesh.h cooks it, its offsets moved to the buffers every mesh shares.
struct VirtualCluster
{
    vec4 bounds;
    vec4 lodBounds;
    vec4 parentBounds;
    float lodError;
    float parentError;
    // Into the links: its vertices, each the number of a vertex, and its triangles, each
    // three places in its vertices, eight bits a place.
    uint vertexOffset;
    uint triangleOffset;
    uint vertexCount;
    uint triangleCount;
    uint material;
    // On the GPU, not its level: its page among every mesh's, and two bits (below).
    uint page;
};

// At or over this a cluster has no parent.
const float kVirtualNoParent = 3.0e38;

// The pages (VirtualMesh.h). A cluster's record is always here; its vertices and its triangles
// are when its page is. kVirtualPageAway: they are not, and its offsets mean nothing.
// kVirtualSourceAway: the page of the finer clusters it replaces is not here, so it is drawn
// in their place however coarse it is seen. The cull writes a 1 in the buffer of wanted pages
// for each page it draws of, and for each it would draw of were it here, which is how the
// CPU knows what to bring and what may go.
const uint kVirtualPageAway = 0x80000000u;
const uint kVirtualSourceAway = 0x40000000u;
const uint kVirtualPageNumber = 0x0FFFFFFFu;

// An instance is this many words of the instances buffer:
//   0..15   what takes the mesh to clip space, a column after another
//   16..31  what takes it to the world
//   32..34  the eye, in the mesh's own space
//   35      how large an error of 1 is seen at a distance of 1, in errors let go
//   36      the nearest a distance counts, in the mesh's units
//   37      the largest scale of the world matrix
//   38, 39  its clusters: the first, and how many
//   40      how many candidates the instances before it have
//   41      where its materials are in the buffer, a number for each of the mesh's
//   42      how many pixels a length of 1 covers at a distance of 1
//   43      whether it moved: 1 since the frame the history holds, 2 since the one shown last
//   44..59  what took the mesh to that history's clip space, for its motion vectors
//   60..75  the same for the frame shown last
//   76      what it is drawn with: 1 the rasterizer draws every cluster of it (a pixel of
//           it may be left out, or a pass draws it again), 2 it has a highlight, 4 an
//           outline, 8 its dissolve has an edge
//   77..80  its dissolve (dissolve.glsl): how much, the style, and the bottom and the height
//           of the mesh for a sweep
//   81..83  the colour of the dissolve's edge
//   84..86  the highlight's colour, times how strong it is
//   87..89  the outline's colour
const uint kVirtualInstanceWords = 92u;

// A material's number in an instance's list has this bit when its texture cuts pixels out:
// the rasterizer draws its clusters, since compute reads no texture.
const uint kVirtualMaterialCuts = 0x80000000u;
const uint kVirtualMaterialNumber = 0x7FFFFFFFu;

// The visible list holds the clusters taken, in two parts: those drawn in compute, and those
// whose triangles are large on the screen, which the rasterizer draws faster. Each cluster
// takes two words, its instance and its cluster. Word 0 counts the first part, which starts
// at word 8. Words 4 to 7 are what an indirect draw of the second part reads (vertices,
// instances, 0, 0): word 5 counts it, and it starts after the room of the first.
//
// A cluster behind what the last frame drew is set aside by the first phase of the cull, in a
// third part after the room of the second, which word 2 counts. The second phase takes those
// that what this frame drew so far does not hide: the end of the first part's room is kept
// for them and word 1 counts them there, so they can be drawn on their own, and past that
// room they go to the second part. Word 3 counts the clusters left hidden.
const uint kVirtualVisibleHeader = 8u;
const uint kVirtualSecondCount = 1u;
const uint kVirtualAsideCount = 2u;
const uint kVirtualHiddenCount = 3u;
const uint kVirtualHardwareCount = 5u;

// A pixel's identifier: one more than the cluster's place in the visible list times 128,
// plus the triangle.
const uint kVirtualTriangleBits = 7u;
