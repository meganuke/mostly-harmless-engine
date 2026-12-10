#include "MostlyHarmless/Asset.h"
#include "FilesJson.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Mesh.h"
#include "Platform.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstring>
#include <type_traits>
#include <fstream>
#include <vector>

namespace mh
{
namespace
{

constexpr std::uint32_t kMhmsMagic = 0x534D484Du; // 'M','H','M','S' LE
constexpr std::uint32_t kVertexFormatPacked12F32 = 1u;
constexpr std::uint32_t kStridePacked12F32 = 48u;
constexpr std::uint32_t kVertexFormatVertex64 = 2u;
constexpr std::uint32_t kStrideVertex64 = 64u;
static_assert(sizeof(Vertex) == kStrideVertex64, "format 2 stores mh::Vertex as 64 bytes");
constexpr std::uint32_t kIndexTypeU32 = 0u;
constexpr std::uint32_t kIndexTypeU16 = 1u;
constexpr std::size_t kHeaderBytes = 68u;

template <typename T>
bool readPod(const std::vector<std::uint8_t>& data, std::size_t offset, T& out)
{
    static_assert(std::is_trivially_copyable_v<T>);
    if (offset > data.size() || data.size() - offset < sizeof(T))
    {
        return false;
    }
    std::memcpy(&out, data.data() + offset, sizeof(T));
    return true;
}

bool readBytes(
    const std::vector<std::uint8_t>& data,
    std::size_t offset,
    std::size_t byteCount,
    void* out)
{
    if (offset > data.size() || data.size() - offset < byteCount)
    {
        return false;
    }
    if (byteCount > 0)
    {
        std::memcpy(out, data.data() + offset, byteCount);
    }
    return true;
}

bool parseMesh(const nlohmann::json& json, Mesh& mesh)
{
    const auto format = json.value("vertexFormat", nlohmann::json::array());
    if (format.size() != 5 ||
        format[0] != "position" || format[1] != "texCoord" || format[2] != "normal" ||
        format[3] != "tangent" || format[4] != "bitangentSign")
    {
        logError("Unsupported vertexFormat in asset");
        return false;
    }

    const auto& verticesJson = json.at("vertices");
    const auto& indicesJson = json.at("indices");
    if (!verticesJson.is_array() || verticesJson.size() % 12 != 0)
    {
        logError("Asset vertices must be a packed array of 12 floats per vertex");
        return false;
    }

    std::vector<Vertex> vertices(verticesJson.size() / 12);
    for (std::size_t i = 0; i < vertices.size(); ++i)
    {
        const std::size_t b = i * 12;
        vertices[i].position = {
            verticesJson[b + 0].get<float>(),
            verticesJson[b + 1].get<float>(),
            verticesJson[b + 2].get<float>()};
        vertices[i].texCoord = {
            verticesJson[b + 3].get<float>(),
            verticesJson[b + 4].get<float>()};
        vertices[i].normal = {
            verticesJson[b + 5].get<float>(),
            verticesJson[b + 6].get<float>(),
            verticesJson[b + 7].get<float>()};
        vertices[i].tangent = {
            verticesJson[b + 8].get<float>(),
            verticesJson[b + 9].get<float>(),
            verticesJson[b + 10].get<float>()};
        vertices[i].bitangentSign = verticesJson[b + 11].get<float>();
        // color / alpha keep Vertex defaults (white, 1)
    }

    if (!indicesJson.is_array())
    {
        logError("Asset indices must be an array");
        return false;
    }

    const std::uint32_t vertexCount = static_cast<std::uint32_t>(vertices.size());
    std::vector<std::uint32_t> indices;
    indices.reserve(indicesJson.size());
    for (const auto& index : indicesJson)
    {
        const std::uint32_t value = index.get<std::uint32_t>();
        if (vertexCount == 0 || value >= vertexCount)
        {
            logError("Asset index %u out of range for %u vertices", value, vertexCount);
            return false;
        }
        indices.push_back(value);
    }

    mesh.setVertices(std::move(vertices));
    mesh.setIndices(std::move(indices));

    if (json.contains("submeshes"))
    {
        for (const auto& sub : json["submeshes"])
        {
            SubMesh subMesh;
            subMesh.material = sub.value("material", "");
            subMesh.indexOffset = sub.value("indexOffset", 0u);
            subMesh.indexCount = sub.value("indexCount", mesh.indexCount());
            const std::uint64_t end =
                static_cast<std::uint64_t>(subMesh.indexOffset) +
                static_cast<std::uint64_t>(subMesh.indexCount);
            if (end > mesh.indexCount())
            {
                logError(
                    "Asset submesh [%u, %u) exceeds index count %u",
                    subMesh.indexOffset,
                    subMesh.indexCount,
                    mesh.indexCount());
                return false;
            }
            mesh.addSubMesh(std::move(subMesh));
        }
    }

    if (mesh.subMeshes().empty())
    {
        mesh.addSubMesh({"", 0, mesh.indexCount()});
    }

    return true;
}

bool readMeshSkin(
    const std::vector<std::uint8_t>& data,
    std::uint32_t offset,
    std::uint32_t vertexCount,
    MeshSkin& skin)
{
    std::size_t cursor = offset;
    std::uint32_t nodeCount = 0;
    std::uint32_t bindingCount = 0;
    std::uint32_t storedVerts = 0;
    if (!readPod(data, cursor, nodeCount) ||
        !readPod(data, cursor + 4, bindingCount) ||
        !readPod(data, cursor + 8, storedVerts))
    {
        return false;
    }
    cursor += 12;
    if (nodeCount > 4096 || bindingCount > 4096 || storedVerts != vertexCount)
    {
        return false;
    }
    skin.nodes.reserve(nodeCount);
    for (std::uint32_t i = 0; i < nodeCount; ++i)
    {
        std::uint16_t pathLen = 0;
        if (!readPod(data, cursor, pathLen) || pathLen > 1024)
        {
            return false;
        }
        cursor += sizeof(pathLen);
        SkinNode node;
        node.path.resize(pathLen);
        if (pathLen > 0 && !readBytes(data, cursor, pathLen, node.path.data()))
        {
            return false;
        }
        cursor += pathLen;
        float pos[3]{};
        float rot[4]{};
        float scale[3]{};
        if (!readPod(data, cursor, node.parent) ||
            !readBytes(data, cursor + 4, sizeof(pos), pos) ||
            !readBytes(data, cursor + 16, sizeof(rot), rot) ||
            !readBytes(data, cursor + 32, sizeof(scale), scale))
        {
            return false;
        }
        cursor += 4 + sizeof(pos) + sizeof(rot) + sizeof(scale);
        node.position = {pos[0], pos[1], pos[2]};
        node.rotation = quaternion{rot[0], rot[1], rot[2], rot[3]}.normalized();
        node.scale = {scale[0], scale[1], scale[2]};
        if (node.parent < -1 || (node.parent >= 0 && static_cast<std::uint32_t>(node.parent) >= i))
        {
            return false;
        }
        skin.nodes.push_back(std::move(node));
    }
    skin.bindings.reserve(bindingCount);
    for (std::uint32_t i = 0; i < bindingCount; ++i)
    {
        SkinBinding binding;
        if (!readPod(data, cursor, binding.node) ||
            !readBytes(data, cursor + 4, sizeof(binding.offset.m), binding.offset.m))
        {
            return false;
        }
        cursor += 4 + sizeof(binding.offset.m);
        if (binding.node < -1 ||
            (binding.node >= 0 && static_cast<std::uint32_t>(binding.node) >= nodeCount))
        {
            return false;
        }
        skin.bindings.push_back(binding);
    }
    const std::size_t influences = static_cast<std::size_t>(vertexCount) * 4;
    skin.joints.resize(influences);
    skin.weights.resize(influences);
    if (!readBytes(data, cursor, influences * sizeof(std::uint16_t), skin.joints.data()))
    {
        return false;
    }
    cursor += influences * sizeof(std::uint16_t);
    if (!readBytes(data, cursor, influences * sizeof(float), skin.weights.data()))
    {
        return false;
    }
    for (std::size_t i = 0; i < influences; ++i)
    {
        if (skin.joints[i] != 0xFFFFu && skin.joints[i] >= bindingCount)
        {
            skin.joints[i] = 0xFFFFu;
            skin.weights[i] = 0.f;
        }
    }
    return true;
}

bool parseMeshBinary(const std::vector<std::uint8_t>& data, Mesh& mesh)
{
    if (data.size() < kHeaderBytes)
    {
        logError("MHMS mesh truncated (header)");
        return false;
    }

    std::uint32_t magic = 0;
    std::uint16_t versionMajor = 0;
    std::uint16_t versionMinor = 0;
    std::uint32_t flags = 0;
    std::uint32_t vertexFormat = 0;
    std::uint32_t stride = 0;
    std::uint32_t vertexCount = 0;
    std::uint32_t indexType = 0;
    std::uint32_t indexCount = 0;
    std::uint32_t submeshCount = 0;
    std::uint32_t vertsOffset = 0;
    std::uint32_t indicesOffset = 0;
    std::uint32_t submeshesOffset = 0;
    std::uint32_t boundsOffset = 0;
    std::uint32_t skinOffset = 0;
    std::uint32_t morphOffset = 0;
    (void)flags;
    (void)versionMinor;
    (void)boundsOffset;

    if (!readPod(data, 0, magic) || magic != kMhmsMagic)
    {
        logError("MHMS bad magic");
        return false;
    }
    if (!readPod(data, 4, versionMajor) || !readPod(data, 6, versionMinor))
    {
        logError("MHMS truncated version");
        return false;
    }
    if (versionMajor != 1)
    {
        logError("MHMS unsupported version %u.%u", versionMajor, versionMinor);
        return false;
    }
    if (!readPod(data, 8, flags) ||
        !readPod(data, 12, vertexFormat) ||
        !readPod(data, 16, stride) ||
        !readPod(data, 20, vertexCount) ||
        !readPod(data, 24, indexType) ||
        !readPod(data, 28, indexCount) ||
        !readPod(data, 32, submeshCount) ||
        !readPod(data, 36, vertsOffset) ||
        !readPod(data, 40, indicesOffset) ||
        !readPod(data, 44, submeshesOffset) ||
        !readPod(data, 48, boundsOffset) ||
        !readPod(data, 52, skinOffset) ||
        !readPod(data, 56, morphOffset))
    {
        logError("MHMS truncated header");
        return false;
    }

    const bool format1 = vertexFormat == kVertexFormatPacked12F32 && stride == kStridePacked12F32;
    const bool format2 = vertexFormat == kVertexFormatVertex64 && stride == kStrideVertex64;
    if (!format1 && !format2)
    {
        logError(
            "MHMS unsupported vertexFormat=%u stride=%u (need format 1 stride 48 or format 2 stride 64)",
            vertexFormat,
            stride);
        return false;
    }
    if (format2 && (vertsOffset % 16u) != 0u)
    {
        logError("MHMS format 2 vertex blob is not 16-byte aligned (offset %u)", vertsOffset);
        return false;
    }
    if (indexType != kIndexTypeU32 && indexType != kIndexTypeU16)
    {
        logError("MHMS unsupported indexType %u", indexType);
        return false;
    }

    const std::uint64_t vertsBytes =
        static_cast<std::uint64_t>(vertexCount) * static_cast<std::uint64_t>(stride);
    if (vertsOffset > data.size() ||
        vertsBytes > data.size() - vertsOffset ||
        vertsBytes / stride != vertexCount)
    {
        logError("MHMS vertex blob truncated or overflow");
        return false;
    }

    const std::uint32_t indexStride = (indexType == kIndexTypeU16) ? 2u : 4u;
    const std::uint64_t indicesBytes =
        static_cast<std::uint64_t>(indexCount) * static_cast<std::uint64_t>(indexStride);
    if (indicesOffset > data.size() ||
        indicesBytes > data.size() - indicesOffset ||
        (indexCount != 0 && indicesBytes / indexStride != indexCount))
    {
        logError("MHMS index blob truncated or overflow");
        return false;
    }

    std::vector<Vertex> vertices(vertexCount);
    if (format2)
    {
        if (vertexCount > 0 &&
            !readBytes(
                data,
                vertsOffset,
                static_cast<std::size_t>(vertsBytes),
                vertices.data()))
        {
            logError("MHMS format 2 vertex read failed");
            return false;
        }
    }
    else
    {
        for (std::uint32_t i = 0; i < vertexCount; ++i)
        {
            float packed[12];
            const std::size_t off =
                static_cast<std::size_t>(vertsOffset) + static_cast<std::size_t>(i) * stride;
            if (!readBytes(data, off, sizeof(packed), packed))
            {
                logError("MHMS vertex read failed at %u", i);
                return false;
            }
            // Packed12F32: pos3, normal3, uv2, tangent3, bitangentSign1
            vertices[i].position = {packed[0], packed[1], packed[2]};
            vertices[i].normal = {packed[3], packed[4], packed[5]};
            vertices[i].texCoord = {packed[6], packed[7]};
            vertices[i].tangent = {packed[8], packed[9], packed[10]};
            vertices[i].bitangentSign = packed[11];
            // color / alpha keep Vertex defaults (white, 1)
        }
    }

    std::vector<std::uint32_t> indices(indexCount);
    if (indexType == kIndexTypeU32)
    {
        if (!readBytes(
                data,
                indicesOffset,
                static_cast<std::size_t>(indicesBytes),
                indices.data()))
        {
            logError("MHMS u32 index read failed");
            return false;
        }
    }
    else
    {
        std::vector<std::uint16_t> narrow(indexCount);
        if (!readBytes(
                data,
                indicesOffset,
                static_cast<std::size_t>(indicesBytes),
                narrow.data()))
        {
            logError("MHMS u16 index read failed");
            return false;
        }
        for (std::uint32_t i = 0; i < indexCount; ++i)
        {
            indices[i] = narrow[i];
        }
    }

    for (std::uint32_t i = 0; i < indexCount; ++i)
    {
        if (vertexCount == 0 || indices[i] >= vertexCount)
        {
            logError("MHMS index %u out of range for %u vertices", indices[i], vertexCount);
            return false;
        }
    }

    mesh.setVertices(std::move(vertices));
    mesh.setIndices(std::move(indices));

    std::size_t cursor = submeshesOffset;
    for (std::uint32_t s = 0; s < submeshCount; ++s)
    {
        std::uint16_t nameLen = 0;
        if (!readPod(data, cursor, nameLen))
        {
            logError("MHMS submesh %u truncated nameLen", s);
            return false;
        }
        cursor += sizeof(nameLen);

        std::string name;
        name.resize(nameLen);
        if (nameLen > 0 && !readBytes(data, cursor, nameLen, name.data()))
        {
            logError("MHMS submesh %u truncated name", s);
            return false;
        }
        cursor += nameLen;

        std::uint32_t indexOffset = 0;
        std::uint32_t subIndexCount = 0;
        if (!readPod(data, cursor, indexOffset) ||
            !readPod(data, cursor + sizeof(std::uint32_t), subIndexCount))
        {
            logError("MHMS submesh %u truncated range", s);
            return false;
        }
        cursor += sizeof(std::uint32_t) * 2;

        const std::uint64_t end =
            static_cast<std::uint64_t>(indexOffset) +
            static_cast<std::uint64_t>(subIndexCount);
        if (end > mesh.indexCount())
        {
            logError(
                "MHMS submesh [%u, %u) exceeds index count %u",
                indexOffset,
                subIndexCount,
                mesh.indexCount());
            return false;
        }

        mesh.addSubMesh({std::move(name), indexOffset, subIndexCount});
    }

    if (mesh.subMeshes().empty())
    {
        mesh.addSubMesh({"", 0, mesh.indexCount()});
    }

    if (skinOffset != 0)
    {
        MeshSkin skin;
        if (readMeshSkin(data, skinOffset, mesh.vertexCount(), skin))
        {
            mesh.setSkin(std::move(skin));
        }
        else
        {
            logError("MHMS skin blob ignored");
        }
    }

    // The blend shapes: a count, then for each its name, how many vertices it moves, those
    // vertices, their position deltas and their normal deltas.
    if (morphOffset != 0)
    {
        std::size_t at = morphOffset;
        std::uint32_t morphCount = 0;
        bool ok = readPod(data, at, morphCount) && morphCount <= 4096;
        at += 4;
        std::vector<MeshMorph> morphs;
        for (std::uint32_t m = 0; ok && m < morphCount; ++m)
        {
            std::uint16_t nameLen = 0;
            std::uint32_t moved = 0;
            ok = readPod(data, at, nameLen) && at + 2 + nameLen + 4 <= data.size();
            if (!ok)
            {
                break;
            }
            MeshMorph morph;
            morph.name.assign(reinterpret_cast<const char*>(data.data() + at + 2), nameLen);
            at += 2 + nameLen;
            ok = readPod(data, at, moved) && moved <= mesh.vertexCount() &&
                 at + 4 + static_cast<std::size_t>(moved) * 28 <= data.size();
            if (!ok)
            {
                break;
            }
            at += 4;
            morph.vertices.resize(moved);
            morph.positions.resize(moved);
            morph.normals.resize(moved);
            if (moved > 0)
            {
                std::memcpy(morph.vertices.data(), data.data() + at, static_cast<std::size_t>(moved) * 4);
                at += static_cast<std::size_t>(moved) * 4;
                std::vector<float> deltas(static_cast<std::size_t>(moved) * 6);
                std::memcpy(deltas.data(), data.data() + at, deltas.size() * 4);
                at += deltas.size() * 4;
                for (std::uint32_t i = 0; i < moved; ++i)
                {
                    morph.positions[i] = {deltas[i * 3], deltas[i * 3 + 1], deltas[i * 3 + 2]};
                    const std::size_t n = (static_cast<std::size_t>(moved) + i) * 3;
                    morph.normals[i] = {deltas[n], deltas[n + 1], deltas[n + 2]};
                }
            }
            morphs.push_back(std::move(morph));
        }
        if (ok)
        {
            mesh.setMorphs(std::move(morphs));
        }
        else
        {
            logError("MHMS blend shapes ignored");
        }
    }

    return true;
}

bool looksLikeJson(const std::vector<std::uint8_t>& data)
{
    std::size_t i = 0;
    // UTF-8 BOM
    if (data.size() >= 3 && data[0] == 0xEFu && data[1] == 0xBBu && data[2] == 0xBFu)
    {
        i = 3;
    }
    while (i < data.size() &&
           (data[i] == ' ' || data[i] == '\t' || data[i] == '\n' || data[i] == '\r'))
    {
        ++i;
    }
    return i < data.size() && data[i] == static_cast<std::uint8_t>('{');
}

bool isMhmsMagic(const std::vector<std::uint8_t>& data)
{
    if (data.size() < 4)
    {
        return false;
    }
    std::uint32_t magic = 0;
    std::memcpy(&magic, data.data(), 4);
    return magic == kMhmsMagic;
}

std::vector<std::uint8_t> readFileBytes(const std::filesystem::path& path)
{
    mh::files::Stream file(path);
    if (!file)
    {
        return {};
    }
    file.seekg(0, std::ios::end);
    const auto size = file.tellg();
    if (size < 0)
    {
        return {};
    }
    file.seekg(0, std::ios::beg);
    std::vector<std::uint8_t> data(static_cast<std::size_t>(size));
    if (!data.empty())
    {
        file.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
        if (!file)
        {
            return {};
        }
    }
    return data;
}

} // namespace

bool meshHasVertexColor(const Mesh& mesh)
{
    const Vertex* vertices = mesh.vertices();
    for (std::uint32_t i = 0; vertices && i < mesh.vertexCount(); ++i)
    {
        const Vertex& vertex = vertices[i];
        if (vertex.color.x != 1.f || vertex.color.y != 1.f || vertex.color.z != 1.f || vertex.alpha != 1.f)
        {
            return true;
        }
    }
    return false;
}

bool writeMeshBinary(const Mesh& mesh, const std::filesystem::path& path)
{
    return writeMeshBinary(
        mesh, path, meshHasVertexColor(mesh) ? kVertexFormatVertex64 : kVertexFormatPacked12F32);
}

bool writeMeshBinary(const Mesh& mesh, const std::filesystem::path& path, std::uint32_t vertexFormat)
{
    if (vertexFormat != kVertexFormatPacked12F32 && vertexFormat != kVertexFormatVertex64)
    {
        logError("MHMS writer vertexFormat %u is not 1 or 2", vertexFormat);
        return false;
    }
    const bool packed64 = vertexFormat == kVertexFormatVertex64;
    const std::uint32_t stride = packed64 ? kStrideVertex64 : kStridePacked12F32;
    const std::uint32_t vertexCount = mesh.vertexCount();
    const std::uint32_t indexCount = mesh.indexCount();
    const auto& subMeshes = mesh.subMeshes();
    const std::uint32_t submeshCount = static_cast<std::uint32_t>(subMeshes.size());

    std::uint32_t vertsOffset = static_cast<std::uint32_t>(kHeaderBytes);
    if (packed64)
    {
        vertsOffset = (vertsOffset + 15u) & ~15u;
    }
    const std::uint64_t vertsBytes =
        static_cast<std::uint64_t>(vertexCount) * stride;
    if (vertsOffset + vertsBytes > 0xFFFFFFFFull)
    {
        logError("MHMS vertex blob too large");
        return false;
    }
    const std::uint32_t indicesOffset =
        static_cast<std::uint32_t>(vertsOffset + vertsBytes);
    const std::uint64_t indicesBytes =
        static_cast<std::uint64_t>(indexCount) * sizeof(std::uint32_t);
    if (static_cast<std::uint64_t>(indicesOffset) + indicesBytes > 0xFFFFFFFFull)
    {
        logError("MHMS index blob too large");
        return false;
    }
    const std::uint32_t submeshesOffset =
        static_cast<std::uint32_t>(indicesOffset + indicesBytes);

    std::vector<std::uint8_t> file(vertsOffset, 0);
    auto w16 = [&](std::size_t off, std::uint16_t v) {
        std::memcpy(file.data() + off, &v, sizeof(v));
    };
    auto w32 = [&](std::size_t off, std::uint32_t v) {
        std::memcpy(file.data() + off, &v, sizeof(v));
    };

    w32(0, kMhmsMagic);
    w16(4, 1);
    w16(6, 0);
    w32(8, 0); // flags
    w32(12, vertexFormat);
    w32(16, stride);
    w32(20, vertexCount);
    w32(24, kIndexTypeU32);
    w32(28, indexCount);
    w32(32, submeshCount);
    w32(36, vertsOffset);
    w32(40, indicesOffset);
    w32(44, submeshesOffset);
    w32(48, 0); // boundsOffset
    w32(52, 0);
    w32(56, 0);
    w32(60, 0);
    w32(64, 0);

    const Vertex* verts = mesh.vertices();
    if (packed64)
    {
        if (vertexCount > 0 && verts)
        {
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(verts);
            file.insert(file.end(), bytes, bytes + static_cast<std::size_t>(vertsBytes));
        }
    }
    else
    {
        for (std::uint32_t i = 0; i < vertexCount; ++i)
        {
            // Packed12F32 on disk: pos3, normal3, uv2, tangent3, bitangentSign1
            float packed[12] = {
                verts[i].position.x,
                verts[i].position.y,
                verts[i].position.z,
                verts[i].normal.x,
                verts[i].normal.y,
                verts[i].normal.z,
                verts[i].texCoord.x,
                verts[i].texCoord.y,
                verts[i].tangent.x,
                verts[i].tangent.y,
                verts[i].tangent.z,
                verts[i].bitangentSign};
            const auto* bytes = reinterpret_cast<const std::uint8_t*>(packed);
            file.insert(file.end(), bytes, bytes + sizeof(packed));
        }
    }

    const std::uint32_t* inds = mesh.indices();
    const auto* ib = reinterpret_cast<const std::uint8_t*>(inds);
    file.insert(file.end(), ib, ib + static_cast<std::size_t>(indicesBytes));

    for (const auto& sub : subMeshes)
    {
        if (sub.material.size() > 0xFFFFu)
        {
            logError("MHMS submesh material name too long");
            return false;
        }
        const std::uint16_t nameLen = static_cast<std::uint16_t>(sub.material.size());
        const auto* nl = reinterpret_cast<const std::uint8_t*>(&nameLen);
        file.insert(file.end(), nl, nl + sizeof(nameLen));
        file.insert(
            file.end(),
            reinterpret_cast<const std::uint8_t*>(sub.material.data()),
            reinterpret_cast<const std::uint8_t*>(sub.material.data()) + nameLen);
        std::uint32_t indexOffset = sub.indexOffset;
        std::uint32_t subIndexCount = sub.indexCount;
        const auto* io = reinterpret_cast<const std::uint8_t*>(&indexOffset);
        file.insert(file.end(), io, io + sizeof(indexOffset));
        const auto* ic = reinterpret_cast<const std::uint8_t*>(&subIndexCount);
        file.insert(file.end(), ic, ic + sizeof(subIndexCount));
    }

    const MeshSkin* skin = mesh.skin();
    if (skin && file.size() <= 0xFFFFFFFFull)
    {
        const auto append = [&](const void* bytes, std::size_t size) {
            const auto* raw = static_cast<const std::uint8_t*>(bytes);
            file.insert(file.end(), raw, raw + size);
        };
        const std::uint32_t skinOffset = static_cast<std::uint32_t>(file.size());
        w32(52, skinOffset);
        const std::uint32_t nodeCount = static_cast<std::uint32_t>(skin->nodes.size());
        const std::uint32_t bindingCount = static_cast<std::uint32_t>(skin->bindings.size());
        append(&nodeCount, sizeof(nodeCount));
        append(&bindingCount, sizeof(bindingCount));
        append(&vertexCount, sizeof(vertexCount));
        for (const SkinNode& node : skin->nodes)
        {
            const std::uint16_t pathLen = static_cast<std::uint16_t>(
                std::min<std::size_t>(node.path.size(), 1024));
            append(&pathLen, sizeof(pathLen));
            append(node.path.data(), pathLen);
            append(&node.parent, sizeof(node.parent));
            const float pos[3] = {node.position.x, node.position.y, node.position.z};
            const float rot[4] = {node.rotation.x, node.rotation.y, node.rotation.z, node.rotation.w};
            const float scale[3] = {node.scale.x, node.scale.y, node.scale.z};
            append(pos, sizeof(pos));
            append(rot, sizeof(rot));
            append(scale, sizeof(scale));
        }
        for (const SkinBinding& binding : skin->bindings)
        {
            append(&binding.node, sizeof(binding.node));
            append(binding.offset.m, sizeof(binding.offset.m));
        }
        append(skin->joints.data(), skin->joints.size() * sizeof(std::uint16_t));
        append(skin->weights.data(), skin->weights.size() * sizeof(float));
    }

    if (mesh.morphCount() > 0 && file.size() <= 0xFFFFFFFFull)
    {
        const auto append = [&](const void* bytes, std::size_t size) {
            const auto* raw = static_cast<const std::uint8_t*>(bytes);
            file.insert(file.end(), raw, raw + size);
        };
        w32(56, static_cast<std::uint32_t>(file.size()));
        const std::uint32_t morphCount = mesh.morphCount();
        append(&morphCount, sizeof(morphCount));
        for (std::uint32_t m = 0; m < morphCount; ++m)
        {
            const MeshMorph& morph = *mesh.morph(m);
            const std::uint16_t nameLen = static_cast<std::uint16_t>(std::min<std::size_t>(morph.name.size(), 1024));
            const std::uint32_t moved = static_cast<std::uint32_t>(morph.vertices.size());
            append(&nameLen, sizeof(nameLen));
            append(morph.name.data(), nameLen);
            append(&moved, sizeof(moved));
            append(morph.vertices.data(), static_cast<std::size_t>(moved) * 4);
            for (const vector3& delta : morph.positions)
            {
                const float xyz[3] = {delta.x, delta.y, delta.z};
                append(xyz, sizeof(xyz));
            }
            for (const vector3& delta : morph.normals)
            {
                const float xyz[3] = {delta.x, delta.y, delta.z};
                append(xyz, sizeof(xyz));
            }
        }
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        logError("Failed to write MHMS mesh: %s", path.string().c_str());
        return false;
    }
    out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    if (!out)
    {
        logError("Failed to flush MHMS mesh: %s", path.string().c_str());
        return false;
    }
    return true;
}

std::unique_ptr<Asset> Asset::load(const std::filesystem::path& path)
{
    const auto resolved = resolveResourcePath(path);
    auto bytes = readFileBytes(resolved);
    if (bytes.empty())
    {
        // Distinguish empty file vs missing: try open check
        mh::files::Stream probe(resolved);
        if (!probe)
        {
            logError("Failed to open mesh: %s", resolved.string().c_str());
            return nullptr;
        }
        // Empty file is invalid for both formats
        logError("Mesh file empty: %s", resolved.string().c_str());
        return nullptr;
    }

    auto asset = std::make_unique<Asset>();
    asset->m_mesh = std::make_unique<Mesh>();

    if (isMhmsMagic(bytes))
    {
        asset->m_name = resolved.stem().string();
        if (!parseMeshBinary(bytes, *asset->m_mesh))
        {
            return nullptr;
        }
    }
    else if (looksLikeJson(bytes) || looksLikeBinaryJson(bytes))
    {
        nlohmann::json json;
        try
        {
            json = looksLikeBinaryJson(bytes) ? nlohmann::json::from_msgpack(bytes.begin(), bytes.end())
                                              : nlohmann::json::parse(bytes.begin(), bytes.end());
        }
        catch (const std::exception& ex)
        {
            logError("Failed to parse mesh %s: %s", resolved.string().c_str(), ex.what());
            return nullptr;
        }

        asset->m_name = json.value("name", resolved.stem().string());
        if (!parseMesh(json, *asset->m_mesh))
        {
            return nullptr;
        }
    }
    else
    {
        logError(
            "Unrecognized mesh format (need MHMS magic or JSON object): %s",
            resolved.string().c_str());
        return nullptr;
    }

    logInfo(
        "Loaded mesh %s (%u verts, %u indices)",
        asset->m_name.c_str(),
        asset->m_mesh->vertexCount(),
        asset->m_mesh->indexCount());
    return asset;
}

Asset::~Asset() = default;

} // namespace mh
