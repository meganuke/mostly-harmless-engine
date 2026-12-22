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

// How large an error is seen from an eye: over the distance to the near side of its sphere,
// and no nearer than `nearest`. scale is how large an error of 1 is seen at a distance of 1.
float virtualSeen(vec4 sphere, float error, vec3 eye, float scale, float nearest)
{
    if (error >= kVirtualNoParent)
    {
        return kVirtualNoParent;
    }
    return error * scale / max(distance(sphere.xyz, eye) - sphere.w, nearest);
}

// The tree of pages. The clusters of a page share the sphere and the error of the coarser form
// that replaces them, so one test says for all of them whether that form is fine enough. When
// it is, it is for every finer page under it as well: a parent's sphere holds its children's
// and its error is no smaller. So the pages of a mesh hang in a tree, each from one of the
// pages that hold the clusters that replace its own and page 0 at the root, and a page that
// fails its test takes everything under it along. virtual_walk.comp goes through the tree of
// each instance and hands the cull the clusters of the pages that pass, the candidates, so
// the cull looks at those and not at every cluster of every instance.
//
// A mesh's tree in the tree's buffer, from the word its instances name:
//   0       where its nodes start, in words from this one
//   1       where its lists of nodes above start
//   2, 3    how many spans and how many nodes it has
//   4..     the spans, four words each: the first node, how many nodes, and where the nodes
//           above its first one are in the lists, and how many
// then the nodes, eight words each, in the order of a walk from the root that goes down before
// it goes across, so what hangs from a node comes right after it:
//   0..3    the sphere of the coarser form of its page's clusters, in the mesh's space, which
//           holds everything under the node. A radius under 0: the node always passes
//   4       that form's error; kVirtualNoParent for a page nothing replaces
//   5, 6    its clusters: the first, counted from the mesh's first, and how many. A page with
//           more than a node takes has several nodes in a row
//   7       how many nodes on the first one not under it is
// then the lists: for each span, the nodes its first node hangs from, from the one under the
// root down. A span is a thread's work: it tests those first, and a walk that starts in the
// middle of the tree then knows whether something above left its nodes out.
const uint kVirtualTreeHeader = 4u;
const uint kVirtualTreeSpanWords = 4u;
const uint kVirtualTreeNodeWords = 8u;
// The walk leaves a page out when its coarser form is fine with this much to spare. The cull
// has the last word and tests against 1, so the two never disagree by how each was compiled.
const float kVirtualWalkSlack = 0.999;

// The candidates, from word kVirtualCandidatesHeader, two words each: an instance and a
// cluster. The walk and the cull after it are made in parts, some spans of the instances in
// their order at a time, and a part's candidates start the list again: its words before
// that count each part's, the part's own word (VirtualParams::stream.z) as it is filled. So
// a frame whose clusters are more than the visible list holds leaves out those of its last
// instances, part after part. A part that lists more than the list holds loses nothing: the
// walk's thread does the cull's work on what does not fit.
const uint kVirtualCandidatesHeader = 1024u;

// An instance is this many words of the instances buffer:
//   0..15   what takes the mesh to clip space, a column after another
//   16..31  what takes it to the world
//   32..34  the eye, in the mesh's own space
//   35      how large an error of 1 is seen at a distance of 1, in errors let go
//   36      the nearest a distance counts, in the mesh's units
//   37      the largest scale of the world matrix
//   38, 39  its clusters: the first, and how many
//   40      how many candidates the instances before it have: spans of their trees for the
//           walk, clusters for a cull with no walk before it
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
//   90      where its mesh's tree of pages starts in the tree's buffer (below)
//   91      how many spans that tree has
const uint kVirtualInstanceWords = 92u;

// A material's number in an instance's list has this bit when its texture cuts pixels out:
// the rasterizer draws its clusters, since compute reads no texture. And this one when the
// material has two sides (Material::doubleSided): a triangle of it that faces away from the
// view is drawn as one that faces it, with the normal it has.
const uint kVirtualMaterialCuts = 0x80000000u;
const uint kVirtualMaterialTwoSided = 0x40000000u;
const uint kVirtualMaterialNumber = 0x3FFFFFFFu;

// The motion vectors' draw of the rasterizer's clusters takes every material at once. In a
// frame that has a material with two sides it is made twice: once of the materials with one
// side, the far side of a triangle left out, and once of those with two, no side left out.
// Its parameter says which with one of these, and neither where the frame has no such
// material and the draw is made once. (The highlights and the outline's mask are drawn on
// the side that faces the view alone, whatever the material, as a mesh's are.)
const uint kVirtualDrawOneSided = 16u;
const uint kVirtualDrawTwoSided = 32u;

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
