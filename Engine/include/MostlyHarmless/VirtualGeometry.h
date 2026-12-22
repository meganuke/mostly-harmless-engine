#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/VirtualMesh.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class Material;

// A virtualized mesh in the scene (VirtualMesh.h): a dense model, hundreds of thousands of
// triangles and up, drawn at the detail each part of it needs from where it is seen. The
// node places it; several nodes may draw the same mesh, and its clusters are on the GPU once.
//
// Each frame the GPU takes, of every such mesh in view, the clusters whose error is under a
// pixel and whose coarser form's is not, draws their triangles in compute (most are smaller
// than a pixel; the few clusters seen so near that their triangles are large go to the
// rasterizer), leaves out the clusters behind what it drew, and makes the G-buffer of the result, so the mesh is lit, shadowed by others
// and styled like any other.
//
// Its shadow is cast by the coarse form of the mesh (VirtualMeshData::proxyIndices), a few
// thousand triangles, drawn into the shadow maps as any mesh. A node that moves has motion
// vectors, so temporal anti-aliasing and the motion blur follow it.
//
// It dissolves, takes a highlight and an outline as a GameObject does, and a material that
// cuts pixels out by its texture's alpha does so here. The rasterizer draws the clusters of
// those, every one of them, since compute reads no texture and a later pass draws them again:
// a mesh costs more while it has one of them. Under the Soft toon style its ink line is the
// coarse form's.
//
// Its mesh's vertex colours tint its materials, and a material with two sides
// (Material::doubleSided) is drawn on both, as on a mesh.
//
// What it does not do: its materials are not transparent, and it takes no pose.
//
// A mesh is on the GPU by the page: the record of each cluster always, its triangles when a
// view asks for them, within a memory the scene sets (Scene::setVirtualGeometryMemory).
// What a view needs and is not there yet is drawn coarser until it arrives.
//
// On a renderer that does not draw it, and for a mesh with no virtualized form cooked, the
// mesh is drawn the usual way, whole.
class MH_API VirtualGeometry : public NodeObject
{
public:
    VirtualGeometry();
    ~VirtualGeometry() override;

    // The mesh, as the scene names it (Scene::mesh). Its clusters are in the `.mhvmesh`
    // beside the mesh's file, read the first time it is drawn.
    void setMeshId(std::string id);
    const std::string& meshId() const { return m_meshId; }
    // The library material of each part of the mesh, in the order of its sub-meshes, as a
    // GameObject lists them. A part with none takes the first; with none at all the mesh is
    // drawn with the scene's untextured material.
    void setMaterialIds(std::vector<std::string> ids) { m_materialIds = std::move(ids); }
    const std::vector<std::string>& materialIds() const { return m_materialIds; }
    // Materials given by code, for a scene with no library: one for each part, used in
    // place of the ids where there is one. Not owned, and not saved.
    void setMaterials(std::vector<const Material*> materials) { m_materials = std::move(materials); }
    const std::vector<const Material*>& materials() const { return m_materials; }
    // How large an error is let go, in pixels: 1 by default, from 0.25 to 64. A larger one
    // draws fewer triangles.
    void setPixelError(float pixels);
    float pixelError() const { return m_pixelError; }
    // Whether it casts a shadow: the coarse form of its mesh into the shadow maps, or the
    // mesh itself where it is drawn whole. On by default.
    void setCastShadows(bool cast) { m_castShadows = cast; }
    bool castShadows() const { return m_castShadows; }

    // As GameObject's: how much of it is dissolved away (0 none, 1 all of it), in which
    // style, and the colour of the edge the Edge, Sweep and Noise styles draw.
    void setDissolve(float amount) { m_dissolve = amount < 0.f ? 0.f : (amount > 1.f ? 1.f : amount); }
    float dissolve() const { return m_dissolve; }
    void setDissolveStyle(DissolveStyle style) { m_dissolveStyle = style; }
    DissolveStyle dissolveStyle() const { return m_dissolveStyle; }
    void setDissolveEdgeColor(const vector3& color) { m_dissolveEdgeColor = color; }
    const vector3& dissolveEdgeColor() const { return m_dissolveEdgeColor; }
    // A rim of light toward its silhouette, 0 to 1, and its colour.
    void setHighlight(float amount) { m_highlight = amount < 0.f ? 0.f : (amount > 1.f ? 1.f : amount); }
    float highlight() const { return m_highlight; }
    void setHighlightColor(const vector3& color) { m_highlightColor = color; }
    const vector3& highlightColor() const { return m_highlightColor; }
    // A bright border a few pixels outside what is seen of it.
    void setOutline(bool enabled) { m_outline = enabled; }
    bool outline() const { return m_outline; }
    void setOutlineColor(const vector3& color) { m_outlineColor = color; }
    const vector3& outlineColor() const { return m_outlineColor; }

    // The clusters. Set by code for a mesh it made (buildVirtualMesh); otherwise the scene
    // sets what it read from the mesh's file.
    void setData(std::shared_ptr<const VirtualMeshData> data);
    const std::shared_ptr<const VirtualMeshData>& data() const { return m_data; }
    // True once the scene looked for the mesh's file and found none: it stops looking.
    bool dataMissing() const { return m_dataMissing; }
    void setDataMissing(bool missing) { m_dataMissing = missing; }
    // What the renderer is handed as the object of the draw when this is drawn whole
    // (RenderSystem::drawMesh's motionObject). A renderer reads a mesh's effects from that
    // object and takes it for a GameObject, which a VirtualGeometry is not: this is one of
    // its own, with no effect on, that names the draw from one frame to the next so a node
    // that moves has its motion vectors.
    const GameObject* wholeObject() const { return m_wholeObject.get(); }

private:
    std::string m_meshId;
    std::vector<std::string> m_materialIds;
    float m_pixelError = 1.f;
    bool m_castShadows = true;
    std::shared_ptr<const VirtualMeshData> m_data;
    bool m_dataMissing = false;
    std::vector<const Material*> m_materials;
    float m_dissolve = 0.f;
    DissolveStyle m_dissolveStyle = DissolveStyle::Points;
    vector3 m_dissolveEdgeColor{1.f, 1.f, 1.f};
    float m_highlight = 0.f;
    vector3 m_highlightColor{1.f, 1.f, 1.f};
    bool m_outline = false;
    vector3 m_outlineColor{1.f, 1.f, 1.f};
    // Appended. wholeObject's.
    std::unique_ptr<GameObject> m_wholeObject;
};

// What the virtualized geometry of a scene's last frames came to (Scene::virtualGeometryStats).
struct VirtualGeometryStats
{
    // Instances in view, and the clusters they have between them. The GPU looks at
    // consideredClusters of them (below).
    std::uint32_t instances = 0;
    std::uint32_t candidates = 0;
    // The clusters it took, some frames ago (the count comes back from the GPU), and the
    // most the list holds: past it clusters are left out.
    std::uint32_t visibleClusters = 0;
    std::uint32_t visibleCapacity = 0;
    // Of those it took, the ones with triangles large on the screen, which the renderer's
    // rasterizer draws. They are not counted in visibleClusters.
    std::uint32_t hardwareClusters = 0;
    std::uint32_t materials = 0;
    // The clusters in view that were not drawn because others were in front of them, and
    // those that came into sight in the frame and were drawn late in it (they are counted in
    // visibleClusters or hardwareClusters as well).
    std::uint32_t hiddenClusters = 0;
    std::uint32_t secondPhaseClusters = 0;
    // The pages of the meshes drawn so far (VirtualMesh.h): how many there are, how many
    // are on the GPU and the bytes they take there, of how many they may take
    // (Scene::setVirtualGeometryMemory).
    std::uint32_t pages = 0;
    std::uint32_t pagesHere = 0;
    std::uint64_t pageBytes = 0;
    std::uint64_t memoryBytes = 0;
    // Since the scene first drew one: pages a view asked for that were not on the GPU, pages
    // read and sent there, and pages let go to make room.
    std::uint64_t pagesAsked = 0;
    std::uint64_t pagesLoaded = 0;
    std::uint64_t pagesDropped = 0;
    // Of candidates, the clusters the GPU looked at one by one, some frames ago: those of the
    // pages that the walk of each mesh's tree of pages did not leave out, because their
    // coarser form is not fine enough from the eye and they are in view. Every candidate,
    // where there is no walk.
    std::uint32_t consideredClusters = 0;
};

} // namespace mh
