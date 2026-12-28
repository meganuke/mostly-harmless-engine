#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Types.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace mh
{

class Animator;
class Mesh;
class RenderSystem;
class Scene;
struct MeshMorph;
struct SceneOnDemand;

// Solid clip while ghost is up. Shadow draws keep the real dissolve.
// Amount 0 leaves the dissolve alone. Amount 1 removes every solid pixel.
// A ghost with no dissolve uses the fine hash. A live dissolve keeps its style.
inline void ghostSolidClip(float dissolve, float dissolveStyle, float ghost, float& amount, float& style)
{
    if (ghost < 0.f)
    {
        ghost = 0.f;
    }
    if (ghost > 1.f)
    {
        ghost = 1.f;
    }
    const float cover = (1.f - dissolve) * (1.f - ghost);
    amount = 1.f - cover;
    style = dissolve > 0.f ? dissolveStyle : 0.f;
}

// Saved on the mesh when it is not the default. Points is the fine clip.
// Edge and Chunks share the block clip. Edge also draws an additive fringe
// while the amount is between 0 and 1. Sweep eats the mesh from the bottom
// of its bounds to the top and uses that same fringe. Noise is smooth islands
// with that fringe. The shader reads these values as floats.
enum class DissolveStyle
{
    Points = 0,
    Edge = 1,
    Chunks = 2,
    Sweep = 3,
    Noise = 4
};

class MH_API GameObject : public NodeObject
{
public:
    GameObject() : NodeObject(NodeObjectKind::GameObject) {}
    ~GameObject() override;
    GameObject(const GameObject&) = delete;
    GameObject& operator=(const GameObject&) = delete;

    void setMesh(Mesh* mesh);
    Mesh* mesh() const { return m_mesh; }

    // Blend shapes: how far on each shape of the mesh is, in the mesh's order (Mesh::morph).
    // With any of them not 0 the object draws a copy of the mesh of its own with the shapes
    // mixed in, made again only when a weight changes; with all at 0 it draws the mesh.
    // Not saved: an ExpressionRig sets them every frame.
    void setMorphWeights(const float* weights, std::size_t count);
    const std::vector<float>& morphWeights() const { return m_morphWeights; }
    // The same, with shapes that are not the mesh's mixed in as well: what an ExpressionRig
    // makes of its deformers (a cheek that puffs), which no mesh has. extra are shapes of
    // the mesh's vertices, with a weight for each; null takes them away. Not saved either.
    void setMorphs(
        const float* weights, std::size_t count, std::shared_ptr<const std::vector<MeshMorph>> extra, const float* extraWeights,
        std::size_t extraCount);
    // True while it draws a copy of the mesh with shapes mixed in.
    bool morphed() const { return m_morphed != nullptr; }
    // The mesh it draws: the deformed copy while there is one, its own copy while a shape is
    // on, the mesh otherwise.
    const Mesh* drawnMesh() const { return m_deformed ? m_deformed.get() : (m_morphed ? m_morphed.get() : m_mesh); }

    // Draws these vertices in place of the mesh's, with the mesh's triangles and materials:
    // what a SoftBody does every frame. One per vertex of the mesh, or nothing changes. Not
    // saved. clearDeformedVertices goes back to the mesh.
    void setDeformedVertices(std::vector<Vertex> vertices);
    void clearDeformedVertices() { m_deformed.reset(); }
    bool deformed() const { return m_deformed != nullptr; }

    void addMaterial(Material* material);
    // Catalog/shared pointers only; owned instance pointers are rejected.
    void setMaterial(Material* material);
    // Shared catalog pointers only — never silently clones. Mutating these
    // affects every GameObject that references the same catalog material.
    const std::vector<Material*>& materials() const { return m_materials; }

    Material* sharedMaterial(std::size_t index = 0) const;
    Material* material(std::size_t index = 0);
    Material* ensureMaterialInstance(std::size_t index);
    bool usingMaterialInstance(std::size_t index) const;
    // The GO-owned clone at index, or null. Never creates one.
    const Material* materialInstance(std::size_t index) const
    {
        return index < m_materialInstances.size() ? m_materialInstances[index].get() : nullptr;
    }
    std::size_t materialInstanceCount() const { return m_materialInstances.size(); }
    bool isOwnedInstance(const Material* material) const;
    // Catalog/shared pointers only; owned instance pointers are rejected.
    void setSharedMaterial(std::size_t index, Material* catalogMat);

    void setLayer(std::uint32_t layer) { m_layer = layer ? layer : kLayerDefault; }
    std::uint32_t layer() const { return m_layer; }

    // Saved when it is not 0. 0 is the solid mesh. 1 leaves no pixels.
    void setDissolve(float amount)
    {
        if (amount < 0.f)
        {
            amount = 0.f;
        }
        if (amount > 1.f)
        {
            amount = 1.f;
        }
        m_dissolve = amount;
    }
    float dissolve() const { return m_dissolve; }

    void setDissolveStyle(DissolveStyle style) { m_dissolveStyle = style; }
    DissolveStyle dissolveStyle() const { return m_dissolveStyle; }

    // Used by Edge. Black queues no fringe. The default is hot white.
    void setDissolveEdgeColor(const vector3& color) { m_dissolveEdgeColor = color; }
    const vector3& dissolveEdgeColor() const { return m_dissolveEdgeColor; }

    // Saved when it is not 0. A view rim. 0 draws nothing. It does not use emissive.
    void setHighlight(float amount)
    {
        if (amount < 0.f)
        {
            amount = 0.f;
        }
        if (amount > 1.f)
        {
            amount = 1.f;
        }
        m_highlight = amount;
    }
    float highlight() const { return m_highlight; }

    // Saved when it is not white. Black queues no rim.
    void setHighlightColor(const vector3& color) { m_highlightColor = color; }
    const vector3& highlightColor() const { return m_highlightColor; }

    // Saved when on. A bright border a few pixels outside the visible silhouette.
    void setOutline(bool enabled) { m_outline = enabled; }
    bool outline() const { return m_outline; }

    // Saved when it is not white.
    void setOutlineColor(const vector3& color) { m_outlineColor = color; }
    const vector3& outlineColor() const { return m_outlineColor; }

    // Saved when on. Replaces the solid surface with refracted water.
    void setWater(bool enabled) { m_water = enabled; }
    bool water() const { return m_water; }

    // Saved when it is not the default blue.
    void setWaterColor(const vector3& color) { m_waterColor = color; }
    const vector3& waterColor() const { return m_waterColor; }

    // Saved when on. An edge pass on this mesh. Color and intensity are its own.
    // Intensity 0 draws nothing. It does not use the material emissive.
    void setFresnel(bool enabled) { m_fresnel = enabled; }
    bool fresnel() const { return m_fresnel; }
    void setFresnelColor(const vector3& color) { m_fresnelColor = color; }
    const vector3& fresnelColor() const { return m_fresnelColor; }
    void setFresnelIntensity(float value)
    {
        if (value < 0.f)
        {
            value = 0.f;
        }
        if (value > 16.f)
        {
            value = 16.f;
        }
        m_fresnelIntensity = value;
    }
    float fresnelIntensity() const { return m_fresnelIntensity; }

    // Saved when on. The mesh box stamps the material instead of drawing a solid.
    void setDecal(bool enabled) { m_decal = enabled; }
    bool decal() const { return m_decal; }

    // Saved when it is not 0. 0 is the solid mesh. 1 leaves the view and draws a shell.
    // The shadow pass does not read this.
    void setGhost(float amount)
    {
        if (amount < 0.f)
        {
            amount = 0.f;
        }
        if (amount > 1.f)
        {
            amount = 1.f;
        }
        m_ghost = amount;
    }
    float ghost() const { return m_ghost; }

    // Saved when it is not white. The shell rim uses it. The fill keeps the albedo.
    void setGhostColor(const vector3& color) { m_ghostColor = color; }
    const vector3& ghostColor() const { return m_ghostColor; }

    // Bind mesh. Skinning is a bone palette on the draw, not a second mesh.
    const Mesh* renderMesh() const;

    void submit(RenderSystem& renderSystem, const Matrix4& world) const;
    // The Animator submit will ask for this mesh's pose, null when the mesh has no skin, no
    // Animator poses it, or mask hides its layer. For Scene, which has the poses of a frame
    // worked out on several threads before it submits (Scene::submitRenderables).
    Animator* poseAnimator(std::uint32_t cullingMask) const;

    // For the engine. The record that a scene loaded on demand keeps of this object
    // (Scene::bringMeshes): the object takes its entry out of it when it is destroyed,
    // on a node or off one.
    void setOnDemandRecord(SceneOnDemand* record) { m_onDemandRecord = record; }

private:
    // The Animator that poses this skinned mesh, found once per tree change instead of
    // searching the hierarchy on every submit.
    Animator* skinAnimator() const;
    mutable Animator* m_skinAnimator = nullptr;
    mutable const Scene* m_skinAnimatorScene = nullptr;
    mutable std::uint64_t m_skinAnimatorVersion = ~0ull;

    Mesh* m_mesh = nullptr;
    std::vector<Material*> m_materials;
    std::vector<std::unique_ptr<Material>> m_materialInstances;
    std::uint32_t m_layer = kLayerDefault;
    float m_dissolve = 0.f;
    DissolveStyle m_dissolveStyle = DissolveStyle::Points;
    vector3 m_dissolveEdgeColor{1.f, 1.f, 1.f};
    float m_highlight = 0.f;
    vector3 m_highlightColor{1.f, 1.f, 1.f};
    bool m_outline = false;
    vector3 m_outlineColor{1.f, 1.f, 1.f};
    bool m_water = false;
    vector3 m_waterColor{0.15f, 0.45f, 0.55f};
    bool m_fresnel = false;
    vector3 m_fresnelColor{1.f, 1.f, 1.f};
    float m_fresnelIntensity = 1.f;
    bool m_decal = false;
    float m_ghost = 0.f;
    vector3 m_ghostColor{1.f, 1.f, 1.f};
    // Appended.
    std::vector<float> m_morphWeights;
    std::unique_ptr<Mesh> m_morphed;
    std::unique_ptr<Mesh> m_deformed;
    // Appended. setMorphs' shapes and their weights; none while every weight is 0.
    std::shared_ptr<const std::vector<MeshMorph>> m_extraMorphs;
    std::vector<float> m_extraWeights;
    // The mesh's content when m_morphed was made of it: the copy is made again when the
    // mesh changes under it, and only then.
    std::uint32_t m_morphedContent = 0;
    // Appended. setOnDemandRecord's.
    SceneOnDemand* m_onDemandRecord = nullptr;
};

} // namespace mh