#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

namespace mh
{

class Mesh;

class MH_API Asset
{
public:
    static std::unique_ptr<Asset> load(const std::filesystem::path& path);

    Asset() = default;
    ~Asset();

    Asset(const Asset&) = delete;
    Asset& operator=(const Asset&) = delete;

    const std::string& name() const { return m_name; }
    Mesh* mesh() const { return m_mesh.get(); }

private:
    std::string m_name;
    std::unique_ptr<Mesh> m_mesh;
};

/// True when a vertex of the mesh has a colour other than white or an alpha other than 1:
/// when it carries vertex colours that a file has to keep.
MH_API bool meshHasVertexColor(const Mesh& mesh);

/// Write MHMS v1. Format 1 is Packed12F32 (48 bytes), with no vertex colour. Format 2 is
/// mh::Vertex (64 bytes, 16-aligned), colour and alpha included.
/// The two-argument write picks for itself: format 2 for a mesh with vertex colours
/// (meshHasVertexColor), which format 1 would drop, and format 1 otherwise.
/// See docs/mesh-format.md.
MH_API bool writeMeshBinary(const Mesh& mesh, const std::filesystem::path& path);
MH_API bool writeMeshBinary(const Mesh& mesh, const std::filesystem::path& path, std::uint32_t vertexFormat);

} // namespace mh
