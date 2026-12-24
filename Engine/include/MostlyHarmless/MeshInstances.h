#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/GpuCompute.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

class Material;
class Mesh;
class RenderSystem;

// Where one copy of a MeshInstances stands, in the space of its node.
struct MeshInstance
{
    vector3 position;
    quaternion rotation;
    vector3 scale{1.f, 1.f, 1.f};
};

// The copy a matrix stands for: where it puts the origin, how it turns and how much it
// scales each axis. A matrix that shears or mirrors has no such copy and comes out near it.
MH_API MeshInstance meshInstanceFrom(const Matrix4& matrix);
// The matrix a copy stands for: what meshInstanceFrom undoes.
MH_API Matrix4 meshInstanceMatrix(const MeshInstance& copy);

// A range of the mesh's indices and what it is drawn with (MeshInstances::submit).
struct MeshInstancesPart
{
    const Material* material = nullptr;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
};

// One mesh drawn many times: props set out by hand or by a script, each with its own
// position, rotation and scale under the node. The whole list reaches the renderer in one
// call for each material of the mesh (RenderSystem::drawMeshInstances), so ten thousand
// copies cost the frame what a few meshes do, where ten thousand nodes are each culled,
// sorted and submitted on their own.
//
// What it gives up for that: the copies are not nodes. They have no collider, no behaviour
// and no selection of their own, they are not culled one by one (all of them are drawn while
// the node is active), and they take no outline, highlight or dissolve. They are opaque: a
// material that is drawn blended is not drawn here. The mesh is drawn as authored, with no
// level of detail and no pose.
//
// On a renderer that does not compute on the GPU the copies are drawn one by one, which
// looks the same.
class MH_API MeshInstances : public NodeObject
{
public:
    MeshInstances();
    ~MeshInstances() override;

    // The mesh, as the scene names it (Scene::mesh).
    void setMeshId(std::string id) { m_meshId = std::move(id); }
    const std::string& meshId() const { return m_meshId; }
    // The library material of each part of the mesh, in the order of its sub-meshes, as a
    // GameObject lists them. A part with none takes the first; with none at all the mesh
    // is drawn with the scene's untextured material.
    void setMaterialIds(std::vector<std::string> ids) { m_materialIds = std::move(ids); }
    const std::vector<std::string>& materialIds() const { return m_materialIds; }
    // On by default.
    void setCastShadows(bool cast) { m_castShadows = cast; }
    bool castShadows() const { return m_castShadows; }

    int count() const { return static_cast<int>(m_instances.size()); }
    const std::vector<MeshInstance>& instances() const { return m_instances; }
    void setInstances(std::vector<MeshInstance> instances);
    // The index of the new copy.
    int add(const MeshInstance& instance);
    // Out of range: nothing changes, and instance() answers a copy at the node.
    void set(int index, const MeshInstance& instance);
    MeshInstance instance(int index) const;
    // The copies after it move down one.
    void remove(int index);
    void clear();
    // A number that changes every time the copies do, and that no two lists share.
    std::uint64_t revision() const { return m_revision; }

    // parts is what Scene worked out from the two ids. world and worldRevision are the
    // node's (Node::worldMatrix, Node::worldRevision).
    void submit(
        RenderSystem& renderSystem,
        const Mesh& mesh,
        const MeshInstancesPart* parts,
        int partCount,
        const Matrix4& world,
        std::uint64_t worldRevision);

    // Gives the renderer its buffer back. Scene::destroyGpu calls it before the renderer
    // goes; the next submit makes the buffer again.
    void releaseGpu();

protected:
    void onDetached() override;

private:
    void placeCopies(const Matrix4& world);

    std::string m_meshId;
    std::vector<std::string> m_materialIds;
    bool m_castShadows = true;
    std::vector<MeshInstance> m_instances;

    // Where each copy is in the world, and what counts every time that changes.
    std::vector<Matrix4> m_worlds;
    bool m_placed = false;
    std::uint64_t m_placedRevision = 0;
    std::uint64_t m_placement = 1;

    // The records on the GPU: record 0 is never a copy, copy i is record i + 1.
    GpuCompute* m_compute = nullptr;
    std::uint32_t m_buffer = 0;
    std::size_t m_bufferCopies = 0;
    std::vector<InstanceMatrices> m_records;
    std::uint64_t m_uploadedPlacement = 0;
    Matrix4 m_uploadedViewProj;
    bool m_noMemoryLogged = false;
    // Appended. revision's.
    std::uint64_t m_revision = 0;
    void changed();
};

} // namespace mh
