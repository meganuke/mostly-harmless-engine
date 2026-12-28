#include "MostlyHarmless/GameObject.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"

#include <cstdint>
#include <vector>

namespace mh
{

// In Scene.cpp.
void forgetOnDemandObject(SceneOnDemand& record, const GameObject& object);

GameObject::~GameObject()
{
    if (m_onDemandRecord)
    {
        forgetOnDemandObject(*m_onDemandRecord, *this);
    }
}

void GameObject::setMesh(Mesh* mesh)
{
    if (mesh != m_mesh)
    {
        m_mesh = mesh;
        m_morphWeights.clear();
        m_extraMorphs.reset();
        m_extraWeights.clear();
        m_morphed.reset();
        m_deformed.reset();
    }
}

void GameObject::setDeformedVertices(std::vector<Vertex> vertices)
{
    if (!m_mesh || vertices.size() != m_mesh->vertexCount() || vertices.empty())
    {
        return;
    }
    if (!m_deformed)
    {
        m_deformed = std::make_unique<Mesh>();
        m_deformed->setVertices(std::move(vertices));
        m_deformed->setIndices(std::vector<std::uint32_t>(m_mesh->indices(), m_mesh->indices() + m_mesh->indexCount()));
        for (const SubMesh& subMesh : m_mesh->subMeshes())
        {
            m_deformed->addSubMesh(subMesh);
        }
        return;
    }
    m_deformed->setVertices(std::move(vertices));
}

void GameObject::setMorphWeights(const float* weights, std::size_t count)
{
    // The shapes of its own stay as they are.
    const std::shared_ptr<const std::vector<MeshMorph>> extra = m_extraMorphs;
    const std::vector<float> extraWeights = m_extraWeights;
    setMorphs(weights, count, extra, extraWeights.data(), extraWeights.size());
}

void GameObject::setMorphs(
    const float* weights, std::size_t count, std::shared_ptr<const std::vector<MeshMorph>> extra, const float* extraWeights,
    std::size_t extraCount)
{
    const std::uint32_t shapes = m_mesh ? m_mesh->morphCount() : 0u;
    std::vector<float> wanted(shapes, 0.f);
    bool any = false;
    for (std::uint32_t s = 0; s < shapes && s < count && weights; ++s)
    {
        wanted[s] = weights[s] == weights[s] ? weights[s] : 0.f;
        any = any || wanted[s] != 0.f;
    }
    if (!any)
    {
        wanted.clear();
    }
    std::vector<float> wantedExtra(m_mesh && extra ? extra->size() : 0u, 0.f);
    bool anyExtra = false;
    for (std::size_t s = 0; s < wantedExtra.size() && s < extraCount && extraWeights; ++s)
    {
        wantedExtra[s] = extraWeights[s] == extraWeights[s] ? extraWeights[s] : 0.f;
        anyExtra = anyExtra || wantedExtra[s] != 0.f;
    }
    if (!anyExtra)
    {
        wantedExtra.clear();
        extra.reset();
    }
    if (!any && !anyExtra)
    {
        m_morphWeights.clear();
        m_extraMorphs.reset();
        m_extraWeights.clear();
        m_morphed.reset();
        return;
    }
    if (m_morphed && m_morphedContent != m_mesh->contentVersion())
    {
        // The mesh changed under its shapes: the copy has its old triangles and skin.
        m_morphed.reset();
    }
    if (m_morphed && wanted == m_morphWeights && extra == m_extraMorphs && wantedExtra == m_extraWeights)
    {
        return;
    }
    // Other shapes of the same mesh (a deformer being moved) are blended into the same
    // copy: a new one each time would be a new mesh for the renderer to keep, each frame.
    m_morphWeights = wanted;
    m_extraMorphs = std::move(extra);
    m_extraWeights = wantedExtra;
    std::vector<Vertex> blended;
    blendMeshMorphs(
        *m_mesh, m_morphWeights.data(), m_morphWeights.size(), m_extraMorphs ? m_extraMorphs->data() : nullptr, m_extraWeights.data(),
        m_extraWeights.size(), blended);
    if (!m_morphed)
    {
        // The copy has the mesh's triangles, materials and skin; only its vertices change.
        m_morphed = std::make_unique<Mesh>();
        m_morphedContent = m_mesh->contentVersion();
        m_morphed->setVertices(std::move(blended));
        m_morphed->setIndices(std::vector<std::uint32_t>(m_mesh->indices(), m_mesh->indices() + m_mesh->indexCount()));
        for (const SubMesh& subMesh : m_mesh->subMeshes())
        {
            m_morphed->addSubMesh(subMesh);
        }
        if (const MeshSkin* skin = m_mesh->skin())
        {
            m_morphed->setSkin(*skin);
        }
        return;
    }
    m_morphed->setVertices(std::move(blended));
}

const Mesh* GameObject::renderMesh() const
{
    return m_mesh;
}

void GameObject::addMaterial(Material* material)
{
    m_materials.push_back(material);
    m_materialInstances.emplace_back();
}

bool GameObject::isOwnedInstance(const Material* material) const
{
    if (!material)
    {
        return false;
    }
    for (const auto& instance : m_materialInstances)
    {
        if (instance.get() == material)
        {
            return true;
        }
    }
    return false;
}

void GameObject::setMaterial(Material* material)
{
    // Catalog/shared pointers only; owned instances are rejected (clear would free them).
    if (isOwnedInstance(material))
    {
        return;
    }
    m_materialInstances.clear();
    m_materials.clear();
    if (!material)
    {
        return;
    }
    const std::size_t slots = (!m_mesh || m_mesh->subMeshes().empty()) ? 1 : m_mesh->subMeshes().size();
    for (std::size_t i = 0; i < slots; ++i)
    {
        m_materials.push_back(material);
        m_materialInstances.emplace_back();
    }
}

Material* GameObject::sharedMaterial(std::size_t index) const
{
    if (index >= m_materials.size())
    {
        return nullptr;
    }
    return m_materials[index];
}

Material* GameObject::ensureMaterialInstance(std::size_t index)
{
    if (index >= m_materials.size() || !m_materials[index])
    {
        return nullptr;
    }
    if (m_materialInstances.size() <= index)
    {
        m_materialInstances.resize(index + 1);
    }
    if (!m_materialInstances[index])
    {
        m_materialInstances[index] = std::make_unique<Material>(m_materials[index]->clone());
    }
    return m_materialInstances[index].get();
}

Material* GameObject::material(std::size_t index)
{
    return ensureMaterialInstance(index);
}

bool GameObject::usingMaterialInstance(std::size_t index) const
{
    return index < m_materialInstances.size() && static_cast<bool>(m_materialInstances[index]);
}

void GameObject::setSharedMaterial(std::size_t index, Material* catalogMat)
{
    // Catalog/shared pointers only; owned instances are rejected (reset would free them).
    if (isOwnedInstance(catalogMat))
    {
        return;
    }
    if (index >= m_materials.size())
    {
        m_materials.resize(index + 1, nullptr);
    }
    m_materials[index] = catalogMat;
    if (m_materialInstances.size() <= index)
    {
        m_materialInstances.resize(index + 1);
    }
    m_materialInstances[index].reset();
}

namespace
{

Animator* animatorOn(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (Animator* animator = object ? object->asAnimator() : nullptr)
        {
            return animator;
        }
    }
    return nullptr;
}

Animator* findAnimator(Node* node)
{
    if (Animator* self = animatorOn(node))
    {
        return self;
    }
    std::vector<Node*> pending;
    if (node)
    {
        for (const auto& child : node->children())
        {
            if (child)
            {
                pending.push_back(child.get());
            }
        }
    }
    while (!pending.empty())
    {
        Node* current = pending.back();
        pending.pop_back();
        if (Animator* animator = animatorOn(current))
        {
            return animator;
        }
        for (const auto& child : current->children())
        {
            if (child)
            {
                pending.push_back(child.get());
            }
        }
    }
    // Create > Animator is a child of the character, beside Meshes, so the
    // pieces are not descendants of it. A direct child of an ancestor counts.
    // Skip the scene root or one Animator there would drive every character.
    for (Node* up = node ? node->parent() : nullptr; up; up = up->parent())
    {
        if (Animator* animator = animatorOn(up))
        {
            return animator;
        }
        if (!up->parent())
        {
            continue;
        }
        for (const auto& child : up->children())
        {
            if (Animator* animator = child ? animatorOn(child.get()) : nullptr)
            {
                return animator;
            }
        }
    }
    return nullptr;
}

} // namespace

Animator* GameObject::skinAnimator() const
{
    Node* owner = node();
    const Scene* scene = owner ? owner->scene() : nullptr;
    // An Animator added, removed or moved changes the scene structure version.
    if (scene && scene == m_skinAnimatorScene && scene->structureVersion() == m_skinAnimatorVersion)
    {
        return m_skinAnimator;
    }
    m_skinAnimator = findAnimator(owner);
    m_skinAnimatorScene = scene;
    m_skinAnimatorVersion = scene ? scene->structureVersion() : ~0ull;
    return m_skinAnimator;
}

Animator* GameObject::poseAnimator(std::uint32_t cullingMask) const
{
    if (!m_mesh || m_mesh->indexCount() == 0 || !m_mesh->hasSkin() || (m_layer & cullingMask) == 0)
    {
        return nullptr;
    }
    return skinAnimator();
}

void GameObject::submit(RenderSystem& renderSystem, const Matrix4& world) const
{
    if (!m_mesh || m_mesh->indexCount() == 0)
    {
        return;
    }
    if ((m_layer & renderSystem.cullingMask()) == 0)
    {
        return;
    }

    // The Animator samples once per frame and keeps the palette; draws read it in place.
    // Only a skinned mesh with no Animator builds its bind pose here.
    std::vector<Matrix4> bindPose;
    const Matrix4* skin = nullptr;
    std::uint32_t skinCount = 0;
    if (m_mesh->hasSkin())
    {
        if (Animator* animator = skinAnimator())
        {
            // The Animator keeps one palette. If it is about to work out another (a
            // character whose pieces have different skins), the draws that still point at
            // the one it holds are worked out first.
            if (!animator->skinPaletteHeld(*m_mesh))
            {
                renderSystem.flushMeshBatch();
            }
            if (const std::vector<Matrix4>* posed = animator->skinPalette(*m_mesh))
            {
                skin = posed->data();
                skinCount = static_cast<std::uint32_t>(posed->size());
            }
        }
        else if (poseSkin(*m_mesh, nullptr, 0.f, bindPose) && !bindPose.empty())
        {
            skin = bindPose.data();
            skinCount = static_cast<std::uint32_t>(bindPose.size());
        }
    }

    const auto drawSlot = [&](std::size_t slot, std::uint32_t indexOffset, std::uint32_t indexCount) {
        Material* drawMaterial = nullptr;
        if (slot < m_materialInstances.size() && m_materialInstances[slot])
        {
            drawMaterial = m_materialInstances[slot].get();
        }
        else if (slot < m_materials.size())
        {
            drawMaterial = m_materials[slot];
        }
        if (!drawMaterial)
        {
            return;
        }
        renderSystem.drawMesh(
            *drawnMesh(),
            *drawMaterial,
            world,
            indexOffset,
            indexCount,
            skin,
            skinCount,
            this,
            static_cast<std::uint32_t>(slot),
            m_dissolve,
            static_cast<float>(m_dissolveStyle),
            &m_dissolveEdgeColor,
            m_highlight,
            &m_highlightColor,
            m_outline,
            &m_outlineColor,
            m_water,
            &m_waterColor);
    };

    const auto& subMeshes = m_mesh->subMeshes();
    if (subMeshes.empty())
    {
        drawSlot(0, 0, m_mesh->indexCount());
    }
    else
    {
        for (std::size_t i = 0; i < subMeshes.size(); ++i)
        {
            drawSlot(i, subMeshes[i].indexOffset, subMeshes[i].indexCount);
        }
    }
    if (!bindPose.empty())
    {
        // The bind pose built above ends with this call: a renderer that keeps the draws of
        // a batch (RenderSystem::beginMeshBatch) has to read it now.
        renderSystem.flushMeshBatch();
    }
}

} // namespace mh