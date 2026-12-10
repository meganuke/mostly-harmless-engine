#include "BlendImport.h"
#include "SelfExecutable.h"
#include "BlendFile.h"

#include "ImageCook.h"
#include "ProjectFolder.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Quaternion.h"
#include "MostlyHarmless/Types.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#if !defined(_WIN32) && !defined(__linux__) && !defined(__APPLE__)

ModelImportResult importModelFile(const ModelImportRequest& request)
{
    if (blendFileExtension(request.modelPath))
    {
        return importBlendFile(request);
    }
    ModelImportResult result;
    result.error = "Mesh import requires Assimp on Windows";
    return result;
}

#else

#include <assimp/GltfMaterial.h>
#include <assimp/material.h>
#include <assimp/postprocess.h>
#include <assimp/scene.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

namespace
{

using AiImportFileFn = const aiScene* (*)(const char*, unsigned int);
using AiReleaseImportFn = void (*)(const aiScene*);
using AiGetErrorStringFn = const char* (*)();
using AiGetMaterialTextureFn = aiReturn (*)(
    const aiMaterial*,
    aiTextureType,
    unsigned int,
    aiString*,
    aiTextureMapping*,
    unsigned int*,
    ai_real*,
    aiTextureOp*,
    aiTextureMapMode*,
    unsigned int*);
using AiGetMaterialColorFn = aiReturn (*)(const aiMaterial*, const char*, unsigned int, unsigned int, aiColor4D*);
using AiGetMaterialStringFn = aiReturn (*)(const aiMaterial*, const char*, unsigned int, unsigned int, aiString*);
using AiGetMaterialFloatArrayFn =
    aiReturn (*)(const aiMaterial*, const char*, unsigned int, unsigned int, float*, unsigned int*);
using AiGetMaterialPropertyFn = aiReturn (*)(
    const aiMaterial*, const char*, unsigned int, unsigned int, const aiMaterialProperty**);

struct AssimpDll
{
#ifdef _WIN32
    HMODULE module = nullptr;
#else
    void* module = nullptr;
#endif
    AiImportFileFn importFile = nullptr;
    AiReleaseImportFn releaseImport = nullptr;
    AiGetErrorStringFn getErrorString = nullptr;
    AiGetMaterialTextureFn getMaterialTexture = nullptr;
    AiGetMaterialColorFn getMaterialColor = nullptr;
    AiGetMaterialStringFn getMaterialString = nullptr;
    AiGetMaterialFloatArrayFn getMaterialFloatArray = nullptr;
    AiGetMaterialPropertyFn getMaterialProperty = nullptr;
};

#ifdef _WIN32

std::filesystem::path exeDir()
{
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length == MAX_PATH)
    {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(buffer).parent_path();
}

HMODULE loadAssimpModule()
{
    const auto dir = exeDir();
    const wchar_t* names[] = {
        L"assimp-vc143-mtd.dll",
        L"assimp-vc143-mt.dll",
        L"assimp-vc142-mtd.dll",
        L"assimp-vc142-mt.dll",
        L"assimp.dll",
    };
    for (const wchar_t* name : names)
    {
        const auto path = dir / name;
        HMODULE module = LoadLibraryW(path.c_str());
        if (module)
        {
            return module;
        }
    }

    std::error_code ec;
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
    {
        if (!entry.is_regular_file())
        {
            continue;
        }
        const auto filename = entry.path().filename().wstring();
        if (filename.rfind(L"assimp", 0) == 0 && filename.size() > 4 &&
            filename.compare(filename.size() - 4, 4, L".dll") == 0)
        {
            HMODULE module = LoadLibraryW(entry.path().c_str());
            if (module)
            {
                return module;
            }
        }
    }
    return nullptr;
}

#else

// Linux: libassimp beside the editor, where the build puts it (Editor/CMakeLists.txt), under
// the name its SONAME gives it. The Debug build's has a "d".
void* loadAssimpModule()
{
    std::error_code ec;
    const std::filesystem::path self = selfExecutable(ec);
    const std::filesystem::path dir = (ec || self.empty()) ? std::filesystem::current_path() : self.parent_path();
#if defined(__APPLE__)
    for (const char* name : {"libassimpd.5.dylib", "libassimp.5.dylib"})
#else
    for (const char* name : {"libassimpd.so.5", "libassimp.so.5"})
#endif
    {
        if (void* module = dlopen((dir / name).c_str(), RTLD_NOW | RTLD_LOCAL))
        {
            return module;
        }
    }
    for (const auto& entry : std::filesystem::directory_iterator(dir, ec))
    {
        const std::string filename = entry.path().filename().string();
        if (entry.is_regular_file() && filename.rfind("libassimp", 0) == 0
            && (filename.find(".so") != std::string::npos || filename.find(".dylib") != std::string::npos))
        {
            if (void* module = dlopen(entry.path().c_str(), RTLD_NOW | RTLD_LOCAL))
            {
                return module;
            }
        }
    }
    return nullptr;
}

#endif

bool bindAssimp(AssimpDll& api)
{
#ifdef _WIN32
    api.module = loadAssimpModule();
    if (!api.module)
    {
        return false;
    }
    api.importFile = reinterpret_cast<AiImportFileFn>(GetProcAddress(api.module, "aiImportFile"));
    api.releaseImport = reinterpret_cast<AiReleaseImportFn>(GetProcAddress(api.module, "aiReleaseImport"));
    api.getErrorString = reinterpret_cast<AiGetErrorStringFn>(GetProcAddress(api.module, "aiGetErrorString"));
    api.getMaterialTexture =
        reinterpret_cast<AiGetMaterialTextureFn>(GetProcAddress(api.module, "aiGetMaterialTexture"));
    api.getMaterialColor =
        reinterpret_cast<AiGetMaterialColorFn>(GetProcAddress(api.module, "aiGetMaterialColor"));
    api.getMaterialString =
        reinterpret_cast<AiGetMaterialStringFn>(GetProcAddress(api.module, "aiGetMaterialString"));
    api.getMaterialFloatArray =
        reinterpret_cast<AiGetMaterialFloatArrayFn>(GetProcAddress(api.module, "aiGetMaterialFloatArray"));
    api.getMaterialProperty =
        reinterpret_cast<AiGetMaterialPropertyFn>(GetProcAddress(api.module, "aiGetMaterialProperty"));
    return api.importFile && api.releaseImport;
#else
    api.module = loadAssimpModule();
    if (!api.module)
    {
        return false;
    }
    api.importFile = reinterpret_cast<AiImportFileFn>(dlsym(api.module, "aiImportFile"));
    api.releaseImport = reinterpret_cast<AiReleaseImportFn>(dlsym(api.module, "aiReleaseImport"));
    api.getErrorString = reinterpret_cast<AiGetErrorStringFn>(dlsym(api.module, "aiGetErrorString"));
    api.getMaterialTexture = reinterpret_cast<AiGetMaterialTextureFn>(dlsym(api.module, "aiGetMaterialTexture"));
    api.getMaterialColor = reinterpret_cast<AiGetMaterialColorFn>(dlsym(api.module, "aiGetMaterialColor"));
    api.getMaterialString = reinterpret_cast<AiGetMaterialStringFn>(dlsym(api.module, "aiGetMaterialString"));
    api.getMaterialFloatArray =
        reinterpret_cast<AiGetMaterialFloatArrayFn>(dlsym(api.module, "aiGetMaterialFloatArray"));
    api.getMaterialProperty = reinterpret_cast<AiGetMaterialPropertyFn>(dlsym(api.module, "aiGetMaterialProperty"));
    return api.importFile && api.releaseImport;
#endif
}

void closeAssimp(AssimpDll& api)
{
#ifdef _WIN32
    if (api.module)
    {
        FreeLibrary(api.module);
        api.module = nullptr;
    }
#else
    if (api.module)
    {
        dlclose(api.module);
        api.module = nullptr;
    }
#endif
}

mh::vector3 toEngine(const aiVector3D& v, ModelAxis axis)
{
    if (axis == ModelAxis::BlenderZUp)
    {
        // Blender is Z-up, +Y forward. Engine is Y-up, -Z forward.
        // Rotate -90 degrees around X: (x, y, z) -> (x, z, -y).
        return {v.x, v.z, -v.y};
    }
    return {v.x, v.y, v.z};
}

std::filesystem::path pathFromAssimp(const std::string& raw)
{
    if (raw.empty())
    {
        return {};
    }
    const std::filesystem::path utf8 = mh::pathFromUtf8(raw);
    if (!utf8.empty())
    {
        return utf8;
    }
    return std::filesystem::path(raw);
}

// The first colour set of a mesh, when the file has one. In the Toon and Soft toon
// styles rgb tints the albedo and alpha is the width of the ink line, from 0 to 1. The
// numbers are taken as they are, linear, which is how glTF stores them. A mesh with any
// colour other than white is written with the vertex layout that keeps it
// (writeMeshBinary). A file with no colours leaves the vertex white with alpha 1.
void readVertexColor(const aiMesh* mesh, unsigned int index, mh::Vertex& vertex)
{
    if (!mesh || !mesh->HasVertexColors(0) || index >= mesh->mNumVertices)
    {
        return;
    }
    const aiColor4D& color = mesh->mColors[0][index];
    const auto held = [](float value, float fallback) {
        // A NaN fails the comparison and takes the fallback.
        return value >= 0.f ? value : (value < 0.f ? 0.f : fallback);
    };
    vertex.color = {held(color.r, 1.f), held(color.g, 1.f), held(color.b, 1.f)};
    vertex.alpha = held(color.a, 1.f);
}

// The normal the file gives one vertex. True when it has a usable one: the cook keeps it
// (recalculateMeshBasis with a keep list), so a faceted low-poly model stays faceted and a
// smooth one keeps the author's split edges. False leaves the vertex pointing up, and
// recalculateMeshBasis smooths it up to 80 degrees.
// The Assimp flags leave out aiProcess_GenSmoothNormals so that HasNormals is the file's.
bool readFileNormal(const aiMesh* mesh, unsigned int index, ModelAxis axis, mh::vector3& normal)
{
    if (mesh && mesh->HasNormals() && index < mesh->mNumVertices)
    {
        const mh::vector3 n = toEngine(mesh->mNormals[index], axis);
        const float length = n.length();
        if (std::isfinite(length) && length > 1.0e-6f)
        {
            normal = n / length;
            return true;
        }
    }
    normal = {0.f, 1.f, 0.f};
    return false;
}

// The blend shapes of the mesh the next writeCookedMesh writes: it takes them and leaves
// this empty.
std::vector<mh::MeshMorph> g_pendingMorphs;

bool writeCookedMesh(
    const std::filesystem::path& path,
    const std::string& /*name*/,
    const std::vector<mh::Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const mh::MeshSkin* skin,
    const std::vector<mh::SubMesh>* subMeshes = nullptr)
{
    mh::Mesh mesh;
    mesh.setVertices(std::vector<mh::Vertex>(vertices));
    mesh.setIndices(std::vector<std::uint32_t>(indices));
    if (subMeshes && subMeshes->size() > 1)
    {
        for (const mh::SubMesh& span : *subMeshes)
        {
            mesh.addSubMesh(span);
        }
    }
    else
    {
        mesh.addSubMesh({"", 0, static_cast<std::uint32_t>(indices.size())});
    }
    if (skin)
    {
        mesh.setSkin(*skin);
    }
    if (!g_pendingMorphs.empty())
    {
        mesh.setMorphs(std::move(g_pendingMorphs));
        g_pendingMorphs.clear();
    }
    return mh::writeMeshBinary(mesh, path);
}

const aiNode* findNamedNode(const aiNode* node, const char* name);
std::string nodePathFromRoot(const aiNode* root, const aiNode* node);

mh::Matrix4 fromAssimpMatrix(const aiMatrix4x4& source, bool transpose, ModelAxis axis, float scale)
{
    mh::Matrix4 mapped = mh::Matrix4::identity();
    if (!transpose)
    {
        mapped.m[0] = source.a1;
        mapped.m[1] = source.b1;
        mapped.m[2] = source.c1;
        mapped.m[3] = source.d1;
        mapped.m[4] = source.a2;
        mapped.m[5] = source.b2;
        mapped.m[6] = source.c2;
        mapped.m[7] = source.d2;
        mapped.m[8] = source.a3;
        mapped.m[9] = source.b3;
        mapped.m[10] = source.c3;
        mapped.m[11] = source.d3;
        mapped.m[12] = source.a4;
        mapped.m[13] = source.b4;
        mapped.m[14] = source.c4;
        mapped.m[15] = source.d4;
    }
    else
    {
        mapped.m[0] = source.a1;
        mapped.m[1] = source.a2;
        mapped.m[2] = source.a3;
        mapped.m[3] = source.a4;
        mapped.m[4] = source.b1;
        mapped.m[5] = source.b2;
        mapped.m[6] = source.b3;
        mapped.m[7] = source.b4;
        mapped.m[8] = source.c1;
        mapped.m[9] = source.c2;
        mapped.m[10] = source.c3;
        mapped.m[11] = source.c4;
        mapped.m[12] = source.d1;
        mapped.m[13] = source.d2;
        mapped.m[14] = source.d3;
        mapped.m[15] = source.d4;
    }
    const float safeScale = scale > 1.0e-8f ? scale : 1.f;
    const mh::Matrix4 basis = axis == ModelAxis::BlenderZUp ? mh::Matrix4::rotationX(-90.f) : mh::Matrix4::identity();
    const mh::Matrix4 basisInverse = axis == ModelAxis::BlenderZUp ? mh::Matrix4::rotationX(90.f) : mh::Matrix4::identity();
    const mh::Matrix4 scaleMatrix = mh::Matrix4::scale({safeScale, safeScale, safeScale});
    const mh::Matrix4 scaleInverse = mh::Matrix4::scale({1.f / safeScale, 1.f / safeScale, 1.f / safeScale});
    return scaleMatrix * basis * mapped * basisInverse * scaleInverse;
}

void decomposeBind(const mh::Matrix4& matrix, mh::vector3& position, mh::quaternion& rotation, mh::vector3& scale)
{
    position = {matrix.m[12], matrix.m[13], matrix.m[14]};
    mh::vector3 x{matrix.m[0], matrix.m[1], matrix.m[2]};
    mh::vector3 y{matrix.m[4], matrix.m[5], matrix.m[6]};
    mh::vector3 z{matrix.m[8], matrix.m[9], matrix.m[10]};
    const float determinant = mh::dot(x, mh::cross(y, z));
    scale = {x.length(), y.length(), z.length()};
    if (determinant < 0.f)
    {
        scale.x = -scale.x;
        x = mh::vector3{-x.x, -x.y, -x.z};
    }
    auto axis = [](const mh::vector3& column, float length) {
        if (std::fabs(length) <= 1.0e-8f)
        {
            return mh::vector3{};
        }
        return column * (1.f / length);
    };
    const mh::vector3 rx = axis(x, scale.x);
    const mh::vector3 ry = axis(y, scale.y);
    const mh::vector3 rz = axis(z, scale.z);
    mh::Matrix4 linear = mh::Matrix4::identity();
    linear.m[0] = rx.x;
    linear.m[1] = rx.y;
    linear.m[2] = rx.z;
    linear.m[4] = ry.x;
    linear.m[5] = ry.y;
    linear.m[6] = ry.z;
    linear.m[8] = rz.x;
    linear.m[9] = rz.y;
    linear.m[10] = rz.z;
    rotation = mh::quaternion::fromMatrix(linear).normalized();
}

struct SkinPiece
{
    std::string name;
    std::string path;
    std::string parentPath;
    int material = -1;
    std::uint32_t vertexBegin = 0;
    std::uint32_t vertexCount = 0;
    std::uint32_t indexBegin = 0;
    std::uint32_t indexCount = 0;
};

struct SkinCook
{
    std::vector<mh::Vertex> vertices;
    // One entry per vertex: 1 when the file gave its normal (readFileNormal).
    std::vector<std::uint8_t> keepNormal;
    std::vector<std::uint32_t> indices;
    mh::MeshSkin skin;
    std::vector<SkinPiece> pieces;
    // The file's blend shapes, over the vertices of the whole character.
    std::vector<mh::MeshMorph> morphs;
};

// The blend shapes of the character the last tryCookSkin cooked, over all its vertices.
std::vector<mh::MeshMorph> g_cookMorphs;

const aiNode* findMeshNode(const aiNode* node, unsigned int meshIndex)
{
    if (!node)
    {
        return nullptr;
    }
    for (unsigned int i = 0; i < node->mNumMeshes; ++i)
    {
        if (node->mMeshes[i] == meshIndex)
        {
            return node;
        }
    }
    for (unsigned int i = 0; i < node->mNumChildren; ++i)
    {
        if (const aiNode* found = findMeshNode(node->mChildren[i], meshIndex))
        {
            return found;
        }
    }
    return nullptr;
}

bool sceneHasBones(const aiScene* scene)
{
    if (!scene)
    {
        return false;
    }
    for (unsigned int i = 0; i < scene->mNumMeshes; ++i)
    {
        const aiMesh* mesh = scene->mMeshes[i];
        if (mesh && mesh->mNumBones > 0 && mesh->mBones)
        {
            return true;
        }
    }
    return false;
}

void collectSkinNodes(
    const aiNode* root,
    const aiNode* node,
    int parent,
    bool transpose,
    ModelAxis axis,
    float scale,
    mh::MeshSkin& skin,
    std::unordered_map<std::string, int>& pathToIndex)
{
    if (!node)
    {
        return;
    }
    mh::SkinNode joint;
    joint.parent = parent;
    joint.path = nodePathFromRoot(root, node);
    const mh::Matrix4 local = fromAssimpMatrix(node->mTransformation, transpose, axis, scale);
    decomposeBind(local, joint.position, joint.rotation, joint.scale);
    const int index = static_cast<int>(skin.nodes.size());
    pathToIndex[joint.path] = index;
    skin.nodes.push_back(std::move(joint));
    for (unsigned int i = 0; i < node->mNumChildren; ++i)
    {
        collectSkinNodes(root, node->mChildren[i], index, transpose, axis, scale, skin, pathToIndex);
    }
}

bool cookSkinScene(const aiScene* scene, bool transpose, ModelAxis axis, float scale, SkinCook& out)
{
    out = {};
    if (!scene || !scene->mRootNode || !sceneHasBones(scene))
    {
        return false;
    }
    std::vector<std::uint8_t>* keepNormal = &out.keepNormal;
    std::unordered_map<std::string, int> pathToIndex;
    collectSkinNodes(scene->mRootNode, scene->mRootNode, -1, transpose, axis, scale, out.skin, pathToIndex);
    auto nodeIndexFor = [&](const aiNode* node) -> int {
        if (!node)
        {
            return -1;
        }
        const auto found = pathToIndex.find(nodePathFromRoot(scene->mRootNode, node));
        return found == pathToIndex.end() ? -1 : found->second;
    };

    struct Influence
    {
        int joint = -1;
        float weight = 0.f;
    };
    std::vector<std::vector<Influence>> influences;

    for (unsigned int m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        if (!mesh || mesh->mNumVertices == 0)
        {
            continue;
        }
        if (mesh->mPrimitiveTypes != 0 && (mesh->mPrimitiveTypes & aiPrimitiveType_TRIANGLE) == 0)
        {
            continue;
        }
        const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
        const std::uint32_t indexBase = static_cast<std::uint32_t>(out.indices.size());
        SkinPiece piece;
        piece.vertexBegin = base;
        piece.indexBegin = indexBase;
        const aiNode* owner = findMeshNode(scene->mRootNode, m);
        if (owner && owner->mName.length > 0)
        {
            piece.name = owner->mName.C_Str();
        }
        else
        {
            piece.name = "Mesh";
        }
        piece.path = owner ? nodePathFromRoot(scene->mRootNode, owner) : std::string{};
        if (owner && owner->mParent && owner->mParent != scene->mRootNode)
        {
            piece.parentPath = nodePathFromRoot(scene->mRootNode, owner->mParent);
        }
        if (mesh->mMaterialIndex < scene->mNumMaterials)
        {
            piece.material = static_cast<int>(mesh->mMaterialIndex);
        }
        out.vertices.reserve(out.vertices.size() + mesh->mNumVertices);
        for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
        {
            mh::Vertex vertex{};
            vertex.position = toEngine(mesh->mVertices[i], axis) * scale;
            if (mesh->HasTextureCoords(0))
            {
                vertex.texCoord = {mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y};
            }
            readVertexColor(mesh, i, vertex);
            const bool fileNormal = readFileNormal(mesh, i, axis, vertex.normal);
            if (keepNormal)
            {
                keepNormal->push_back(fileNormal ? 1 : 0);
            }
            if (mesh->HasTangentsAndBitangents())
            {
                vertex.tangent = toEngine(mesh->mTangents[i], axis);
                const mh::vector3 bitangent = toEngine(mesh->mBitangents[i], axis);
                const mh::vector3 crossed = mh::cross(vertex.normal, vertex.tangent);
                vertex.bitangentSign = (mh::dot(crossed, bitangent) < 0.f) ? -1.f : 1.f;
            }
            else
            {
                vertex.tangent = {1.f, 0.f, 0.f};
                vertex.bitangentSign = 1.f;
            }
            out.vertices.push_back(vertex);
        }
        // The mesh's blend shapes: each is the whole mesh in another pose, kept as what it
        // adds to the vertices it moves.
        for (unsigned int a = 0; a < mesh->mNumAnimMeshes; ++a)
        {
            const aiAnimMesh* shape = mesh->mAnimMeshes ? mesh->mAnimMeshes[a] : nullptr;
            if (!shape || !shape->mVertices || shape->mNumVertices != mesh->mNumVertices)
            {
                continue;
            }
            mh::MeshMorph morph;
            morph.name = shape->mName.length > 0 ? std::string(shape->mName.C_Str()) : "shape" + std::to_string(a);
            const bool turns = shape->mNormals != nullptr && mesh->HasNormals();
            for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
            {
                const mh::vector3 moved = (toEngine(shape->mVertices[i], axis) - toEngine(mesh->mVertices[i], axis)) * scale;
                mh::vector3 turned{};
                if (turns)
                {
                    turned = toEngine(shape->mNormals[i], axis) - toEngine(mesh->mNormals[i], axis);
                }
                if (moved.length() < 1.0e-6f * scale && turned.length() < 1.0e-4f)
                {
                    continue;
                }
                morph.vertices.push_back(base + i);
                morph.positions.push_back(moved);
                morph.normals.push_back(turned);
            }
            if (!morph.vertices.empty())
            {
                out.morphs.push_back(std::move(morph));
            }
        }
        influences.resize(out.vertices.size());
        for (unsigned int f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3)
            {
                continue;
            }
            out.indices.push_back(base + face.mIndices[0]);
            out.indices.push_back(base + face.mIndices[1]);
            out.indices.push_back(base + face.mIndices[2]);
        }

        if (mesh->mNumBones > 0 && mesh->mBones)
        {
            for (unsigned int b = 0; b < mesh->mNumBones; ++b)
            {
                const aiBone* bone = mesh->mBones[b];
                if (!bone)
                {
                    continue;
                }
                if (out.skin.bindings.size() >= 65535)
                {
                    return false;
                }
                const aiNode* boneNode = findNamedNode(scene->mRootNode, bone->mName.C_Str());
                mh::SkinBinding binding;
                binding.node = nodeIndexFor(boneNode);
                binding.offset = fromAssimpMatrix(bone->mOffsetMatrix, transpose, axis, scale);
                const int bindingIndex = static_cast<int>(out.skin.bindings.size());
                out.skin.bindings.push_back(binding);
                if (!bone->mWeights)
                {
                    continue;
                }
                for (unsigned int w = 0; w < bone->mNumWeights; ++w)
                {
                    const aiVertexWeight& weight = bone->mWeights[w];
                    const std::size_t vertex = static_cast<std::size_t>(base) + weight.mVertexId;
                    if (vertex >= influences.size() || !(weight.mWeight > 0.f))
                    {
                        continue;
                    }
                    influences[vertex].push_back({bindingIndex, weight.mWeight});
                }
            }
        }
        else
        {
            if (out.skin.bindings.size() >= 65535)
            {
                return false;
            }
            mh::SkinBinding binding;
            binding.node = nodeIndexFor(findMeshNode(scene->mRootNode, m));
            binding.offset = mh::Matrix4::identity();
            const int bindingIndex = static_cast<int>(out.skin.bindings.size());
            out.skin.bindings.push_back(binding);
            for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
            {
                influences[static_cast<std::size_t>(base) + i].push_back({bindingIndex, 1.f});
            }
        }
        piece.vertexCount = static_cast<std::uint32_t>(out.vertices.size()) - piece.vertexBegin;
        piece.indexCount = static_cast<std::uint32_t>(out.indices.size()) - piece.indexBegin;
        if (piece.vertexCount > 0 && piece.indexCount > 0)
        {
            out.pieces.push_back(std::move(piece));
        }
    }

    if (out.vertices.empty() || out.indices.empty() || out.skin.bindings.empty())
    {
        return false;
    }
    out.skin.joints.assign(out.vertices.size() * 4, 0xFFFFu);
    out.skin.weights.assign(out.vertices.size() * 4, 0.f);
    for (std::size_t v = 0; v < influences.size(); ++v)
    {
        auto& list = influences[v];
        std::sort(list.begin(), list.end(), [](const Influence& a, const Influence& b) {
            return a.weight > b.weight;
        });
        if (list.size() > 4)
        {
            list.resize(4);
        }
        float sum = 0.f;
        for (const Influence& influence : list)
        {
            sum += influence.weight;
        }
        if (!(sum > 1.0e-8f))
        {
            continue;
        }
        for (std::size_t i = 0; i < list.size(); ++i)
        {
            out.skin.joints[v * 4 + i] = static_cast<std::uint16_t>(list[i].joint);
            out.skin.weights[v * 4 + i] = list[i].weight / sum;
        }
    }
    return true;
}

struct Bounds
{
    mh::vector3 min{0.f, 0.f, 0.f};
    mh::vector3 max{0.f, 0.f, 0.f};
    bool any = false;
};

Bounds measureBounds(const std::vector<mh::Vertex>& vertices)
{
    Bounds bounds;
    for (const mh::Vertex& vertex : vertices)
    {
        if (!bounds.any)
        {
            bounds.min = vertex.position;
            bounds.max = vertex.position;
            bounds.any = true;
            continue;
        }
        bounds.min.x = std::min(bounds.min.x, vertex.position.x);
        bounds.min.y = std::min(bounds.min.y, vertex.position.y);
        bounds.min.z = std::min(bounds.min.z, vertex.position.z);
        bounds.max.x = std::max(bounds.max.x, vertex.position.x);
        bounds.max.y = std::max(bounds.max.y, vertex.position.y);
        bounds.max.z = std::max(bounds.max.z, vertex.position.z);
    }
    return bounds;
}

float bindPoseError(const std::vector<mh::Vertex>& reference, const SkinCook& cook)
{
    mh::Mesh mesh;
    mesh.setVertices(std::vector<mh::Vertex>(cook.vertices));
    mesh.setIndices(std::vector<std::uint32_t>(cook.indices));
    mesh.setSkin(cook.skin);
    std::vector<mh::Matrix4> palette;
    if (!mh::poseSkin(mesh, nullptr, 0.f, palette))
    {
        return 1.0e30f;
    }
    std::vector<mh::Vertex> posed;
    mh::deformSkinnedMesh(mesh, palette, posed);
    const Bounds left = measureBounds(reference);
    const Bounds right = measureBounds(posed);
    if (!left.any || !right.any)
    {
        return 1.0e30f;
    }
    const mh::vector3 centerDelta{
        (left.min.x + left.max.x) * 0.5f - (right.min.x + right.max.x) * 0.5f,
        (left.min.y + left.max.y) * 0.5f - (right.min.y + right.max.y) * 0.5f,
        (left.min.z + left.max.z) * 0.5f - (right.min.z + right.max.z) * 0.5f};
    const mh::vector3 extentDelta{
        (left.max.x - left.min.x) - (right.max.x - right.min.x),
        (left.max.y - left.min.y) - (right.max.y - right.min.y),
        (left.max.z - left.min.z) - (right.max.z - right.min.z)};
    return centerDelta.length() + extentDelta.length();
}

// Replaces vertices when the file has bones. Picks the matrix layout whose bind
// pose lands on the already-baked static mesh. Rigid parts become one-bone skins
// so they follow the node the clip moves.
bool tryCookSkin(
    AssimpDll& api,
    const ModelImportRequest& request,
    float bakedScale,
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    mh::MeshSkin& skin,
    std::string& warning,
    std::vector<SkinPiece>* pieces = nullptr)
{
    g_cookMorphs.clear();
    const unsigned int flags =
        aiProcess_Triangulate | aiProcess_FlipUVs | aiProcess_LimitBoneWeights;
    const aiScene* animated = api.importFile(mh::pathToUtf8(request.modelPath).c_str(), flags);
    if (!animated || !animated->mRootNode)
    {
        if (animated)
        {
            api.releaseImport(animated);
        }
        warning = "Could not read the skeleton";
        return false;
    }
    if (!sceneHasBones(animated))
    {
        api.releaseImport(animated);
        return false;
    }
    const float scale = bakedScale > 0.f ? bakedScale : 1.f;
    SkinCook direct;
    SkinCook flipped;
    const bool directOk = cookSkinScene(animated, false, request.axis, scale, direct);
    const bool flippedOk = cookSkinScene(animated, true, request.axis, scale, flipped);
    api.releaseImport(animated);
    if (!directOk && !flippedOk)
    {
        warning = "Could not build the skin";
        return false;
    }
    const float directError = directOk ? bindPoseError(vertices, direct) : 1.0e30f;
    const float flippedError = flippedOk ? bindPoseError(vertices, flipped) : 1.0e30f;
    const bool useFlipped = flippedError < directError;
    SkinCook& chosen = useFlipped ? flipped : direct;
    const float error = useFlipped ? flippedError : directError;
    const Bounds reference = measureBounds(vertices);
    const float span = reference.any
        ? mh::vector3{reference.max.x - reference.min.x, reference.max.y - reference.min.y, reference.max.z - reference.min.z}.length()
        : 0.f;
    if (span > 0.f && error > span * 0.25f)
    {
        warning = "Skin bind pose does not match the static mesh";
    }
    mh::logInfo(
        "Skin %s (%zu nodes, %zu bindings, %s, bind error %.3f)",
        request.meshId.c_str(),
        chosen.skin.nodes.size(),
        chosen.skin.bindings.size(),
        useFlipped ? "transposed" : "direct",
        error);
    if (pieces)
    {
        *pieces = std::move(chosen.pieces);
    }
    g_cookMorphs = std::move(chosen.morphs);
    mh::recalculateMeshBasis(chosen.vertices, chosen.indices, chosen.keepNormal);
    vertices = std::move(chosen.vertices);
    indices = std::move(chosen.indices);
    skin = std::move(chosen.skin);
    return true;
}

bool writeBytes(const std::filesystem::path& to, const void* data, std::size_t size)
{
    std::error_code ec;
    std::filesystem::create_directories(to.parent_path(), ec);
    std::ofstream file(to, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        return false;
    }
    file.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    return static_cast<bool>(file);
}

std::string textureExtension(const aiTexture& texture)
{
    std::string hint = texture.achFormatHint;
    for (char& c : hint)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    if (hint == "png" || hint == "jpg" || hint == "jpeg" || hint == "bmp" || hint == "tga" || hint == "tif" ||
        hint == "tiff")
    {
        return "." + hint;
    }
    return ".bin";
}

bool cookEmbedded(
    const aiTexture& texture,
    const std::filesystem::path& destPng,
    mh::ColorSpace colorSpace,
    std::string& error)
{
    if (texture.mHeight == 0)
    {
        const std::filesystem::path temp = destPng.parent_path() / (mh::pathToUtf8(destPng.stem()) + ".import-tmp" + textureExtension(texture));
        if (!writeBytes(temp, texture.pcData, static_cast<std::size_t>(texture.mWidth)))
        {
            error = "Could not decode an embedded texture";
            return false;
        }
        const bool cooked = cookImageFile(temp, destPng, colorSpace, false, error);
        std::error_code ec;
        std::filesystem::remove(temp, ec);
        return cooked;
    }

    const unsigned int width = texture.mWidth;
    const unsigned int height = texture.mHeight;
    mh::Image image;
    image.width = static_cast<int>(width);
    image.height = static_cast<int>(height);
    image.format = (colorSpace == mh::ColorSpace::sRGB) ? mh::PixelFormat::RGBA8Srgb : mh::PixelFormat::RGBA8Unorm;
    image.pixels.resize(static_cast<std::size_t>(width) * height * 4);
    for (unsigned int i = 0; i < width * height; ++i)
    {
        const aiTexel& texel = texture.pcData[i];
        image.pixels[static_cast<std::size_t>(i) * 4 + 0] = texel.r;
        image.pixels[static_cast<std::size_t>(i) * 4 + 1] = texel.g;
        image.pixels[static_cast<std::size_t>(i) * 4 + 2] = texel.b;
        image.pixels[static_cast<std::size_t>(i) * 4 + 3] = texel.a;
    }
    if (!mh::saveImage(destPng, image))
    {
        error = "Could not write cooked PNG";
        return false;
    }
    return true;
}

void appendNote(std::string& warning, const char* label, const std::string& message)
{
    if (message.empty())
    {
        return;
    }
    if (!warning.empty())
    {
        warning += " ";
    }
    warning += label;
    warning += ": ";
    warning += message;
}

std::string cookedRelative(const std::filesystem::path& contentDir, const std::filesystem::path& file)
{
    const std::string relative = projectRelativeUtf8(contentDir, file);
    if (!relative.empty())
    {
        return relative;
    }
    return genericUtf8Path(file.filename());
}

struct PulledTexture
{
    bool referenced = false;
    std::filesystem::path cooked;
    std::string sourceRelative;
    std::string warning;
};

PulledTexture extractTexture(
    const AssimpDll& api,
    const aiScene& scene,
    const aiMaterial* material,
    aiTextureType type,
    const std::filesystem::path& modelDir,
    const std::filesystem::path& projectDir,
    const std::filesystem::path& destPng,
    mh::ColorSpace colorSpace,
    bool archiveExternal,
    std::vector<std::filesystem::path>& createdFiles)
{
    PulledTexture pulled;
    if (!material || !api.getMaterialTexture)
    {
        return pulled;
    }
    aiString path;
    if (api.getMaterialTexture(material, type, 0, &path, nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) !=
        aiReturn_SUCCESS)
    {
        return pulled;
    }
    const std::string raw = path.C_Str();
    if (raw.empty())
    {
        return pulled;
    }
    pulled.referenced = true;

    if (raw[0] == '*')
    {
        const int index = std::atoi(raw.c_str() + 1);
        if (index < 0 || static_cast<unsigned int>(index) >= scene.mNumTextures || !scene.mTextures[index])
        {
            pulled.warning = "Embedded texture is missing";
            return pulled;
        }
        std::string error;
        if (!cookEmbedded(*scene.mTextures[index], destPng, colorSpace, error))
        {
            pulled.warning = error.empty() ? "Could not cook texture" : error;
            return pulled;
        }
        pulled.cooked = destPng;
        return pulled;
    }

    const std::filesystem::path referenced = pathFromAssimp(raw);
    std::filesystem::path from = referenced;
    if (from.is_relative())
    {
        from = modelDir / from;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(from, ec))
    {
        from = modelDir / referenced.filename();
    }
    if (!std::filesystem::is_regular_file(from, ec))
    {
        const std::string name = referenced.filename().empty() ? raw : mh::pathToUtf8(referenced.filename());
        pulled.warning = "Texture file is missing: " + name;
        return pulled;
    }
    std::string error;
    if (!cookImageFile(from, destPng, colorSpace, false, error))
    {
        pulled.warning = error.empty() ? "Could not cook texture" : error;
        return pulled;
    }
    pulled.cooked = destPng;
    if (archiveExternal)
    {
        const std::filesystem::path underSource = referenced.is_relative() ? referenced : referenced.filename();
        std::string archived;
        std::string archiveError;
        bool created = false;
        if (!archiveProjectSource(projectDir, from, underSource, archived, archiveError, &created))
        {
            pulled.warning = archiveError.empty() ? "Could not keep the texture in Source" : archiveError;
        }
        else
        {
            pulled.sourceRelative = archived;
            if (created)
            {
                std::filesystem::path archivedPath = mh::pathFromUtf8(archived);
                if (archivedPath.is_relative())
                {
                    archivedPath = projectDir / archivedPath;
                }
                createdFiles.push_back(std::move(archivedPath));
            }
        }
    }
    return pulled;
}

void collectNamedNodes(const aiNode* node, const char* name, std::vector<const aiNode*>& out)
{
    if (!node || !name)
    {
        return;
    }
    if (std::strcmp(node->mName.C_Str(), name) == 0)
    {
        out.push_back(node);
    }
    for (unsigned int i = 0; i < node->mNumChildren; ++i)
    {
        collectNamedNodes(node->mChildren[i], name, out);
    }
}

int nodeDepth(const aiNode* node)
{
    int depth = 0;
    for (const aiNode* current = node; current; current = current->mParent)
    {
        ++depth;
    }
    return depth;
}

// Mesh objects and bones share names (Head, Root). The first hit is
// the object, whose scale is the FBX unit factor. The bone is the deeper node.
const aiNode* findNamedNode(const aiNode* node, const char* name)
{
    std::vector<const aiNode*> matches;
    collectNamedNodes(node, name, matches);
    const aiNode* best = nullptr;
    int bestDepth = -1;
    for (const aiNode* match : matches)
    {
        const int depth = nodeDepth(match);
        if (depth > bestDepth)
        {
            best = match;
            bestDepth = depth;
        }
    }
    return best;
}

std::string nodePathFromRoot(const aiNode* root, const aiNode* node)
{
    std::vector<std::string> parts;
    for (const aiNode* current = node; current && current != root; current = current->mParent)
    {
        parts.push_back(current->mName.C_Str());
    }
    std::string path;
    for (auto it = parts.rbegin(); it != parts.rend(); ++it)
    {
        if (!path.empty())
        {
            path += '/';
        }
        path += *it;
    }
    return path;
}

std::string sanitizeClipName(const std::string& raw, unsigned int index)
{
    std::string name;
    name.reserve(raw.size());
    for (unsigned char c : raw)
    {
        if (std::isalnum(c) || c == '_' || c == '-')
        {
            name.push_back(static_cast<char>(c));
        }
        else if (c == ' ' || c == '.' || c == '|')
        {
            name.push_back('_');
        }
    }
    while (!name.empty() && name.back() == '_')
    {
        name.pop_back();
    }
    if (name.empty())
    {
        name = "clip";
    }
    if (index > 0)
    {
        name += "_";
        name += std::to_string(index + 1);
    }
    return name;
}

mh::quaternion convertClipRotation(const aiQuaternion& value, ModelAxis axis)
{
    mh::quaternion rotation{value.x, value.y, value.z, value.w};
    rotation = rotation.normalized();
    if (axis != ModelAxis::BlenderZUp)
    {
        return rotation;
    }
    const mh::quaternion rxNeg = mh::quaternion::fromAxisAngle({1.f, 0.f, 0.f}, -90.f);
    const mh::quaternion rxPos = mh::quaternion::fromAxisAngle({1.f, 0.f, 0.f}, 90.f);
    return (rxNeg * rotation * rxPos).normalized();
}

float clipSeconds(double ticks, double ticksPerSecond)
{
    const double rate = ticksPerSecond > 1.0e-8 ? ticksPerSecond : 25.0;
    return static_cast<float>(ticks / rate);
}

// FBX_SCALE_ALL leaves curves in the author's units and bakes the centimeter
// factor into the node matrix. A clip that replaces bind TRS must use that
// same matrix, or the mesh pops off the bind pose. Match the rest key to the
// node. A key that already matches is unchanged.
mh::vector3 clipChannelFactors(const mh::vector3& bindValue, const mh::vector3& restKey)
{
    mh::vector3 factors{1.f, 1.f, 1.f};
    const float rest[3] = {restKey.x, restKey.y, restKey.z};
    const float bind[3] = {bindValue.x, bindValue.y, bindValue.z};
    float* out[3] = {&factors.x, &factors.y, &factors.z};
    for (int i = 0; i < 3; ++i)
    {
        if (std::fabs(rest[i]) <= 1.0e-8f || std::fabs(bind[i] - rest[i]) <= 1.0e-4f)
        {
            continue;
        }
        const float ratio = bind[i] / rest[i];
        if (std::fabs(ratio - 1.f) <= 1.0e-3f)
        {
            continue;
        }
        *out[i] = ratio;
    }
    return factors;
}

void clipBindTrs(
    const aiNode* node,
    ModelAxis axis,
    float bakedScale,
    mh::vector3& position,
    mh::vector3& scale)
{
    position = {0.f, 0.f, 0.f};
    scale = {1.f, 1.f, 1.f};
    if (!node)
    {
        return;
    }
    mh::quaternion rotation;
    const mh::Matrix4 local = fromAssimpMatrix(node->mTransformation, false, axis, bakedScale);
    decomposeBind(local, position, rotation, scale);
}

bool writeImportedClips(
    AssimpDll& api,
    const ModelImportRequest& request,
    float bakedScale,
    const std::filesystem::path& meshPath,
    ModelImportResult& result)
{
    const aiScene* animated = api.importFile(mh::pathToUtf8(request.modelPath).c_str(), 0);
    if (!animated || !animated->mRootNode)
    {
        if (animated)
        {
            api.releaseImport(animated);
        }
        return false;
    }
    if (animated->mNumAnimations == 0 || !animated->mAnimations)
    {
        api.releaseImport(animated);
        return true;
    }

    const float scale = bakedScale > 0.f ? bakedScale : 1.f;
    for (unsigned int a = 0; a < animated->mNumAnimations; ++a)
    {
        const aiAnimation* anim = animated->mAnimations[a];
        if (!anim)
        {
            continue;
        }
        const double ticks = anim->mTicksPerSecond;
        nlohmann::json json = nlohmann::json::object();
        json["duration"] = clipSeconds(anim->mDuration, ticks);
        nlohmann::json tracks = nlohmann::json::array();
        for (unsigned int c = 0; c < anim->mNumChannels; ++c)
        {
            const aiNodeAnim* channel = anim->mChannels ? anim->mChannels[c] : nullptr;
            if (!channel)
            {
                continue;
            }
            const aiNode* node = findNamedNode(animated->mRootNode, channel->mNodeName.C_Str());
            nlohmann::json track = nlohmann::json::object();
            track["path"] = node ? nodePathFromRoot(animated->mRootNode, node) : channel->mNodeName.C_Str();
            mh::vector3 bindPosition;
            mh::vector3 bindScale;
            clipBindTrs(node, request.axis, scale, bindPosition, bindScale);
            nlohmann::json positions = nlohmann::json::array();
            if (channel->mPositionKeys && channel->mNumPositionKeys > 0)
            {
            const aiVectorKey& restKey = channel->mPositionKeys[0];
            const mh::vector3 rest = toEngine(restKey.mValue, request.axis) * scale;
            const mh::vector3 positionFactor = clipChannelFactors(bindPosition, rest);
            for (unsigned int k = 0; k < channel->mNumPositionKeys; ++k)
            {
                const aiVectorKey& key = channel->mPositionKeys[k];
                const mh::vector3 value = toEngine(key.mValue, request.axis) * scale;
                positions.push_back({
                    {"t", clipSeconds(key.mTime, ticks)},
                    {"v", nlohmann::json::array({
                        value.x * positionFactor.x,
                        value.y * positionFactor.y,
                        value.z * positionFactor.z,
                    })},
                });
            }
            }
            nlohmann::json rotations = nlohmann::json::array();
            if (channel->mRotationKeys)
            {
            for (unsigned int k = 0; k < channel->mNumRotationKeys; ++k)
            {
                const aiQuatKey& key = channel->mRotationKeys[k];
                const mh::quaternion value = convertClipRotation(key.mValue, request.axis);
                rotations.push_back({
                    {"t", clipSeconds(key.mTime, ticks)},
                    {"v", nlohmann::json::array({value.x, value.y, value.z, value.w})},
                });
            }
            }
            nlohmann::json scales = nlohmann::json::array();
            if (channel->mScalingKeys && channel->mNumScalingKeys > 0)
            {
            const mh::vector3 scaleFactor = clipChannelFactors(
                bindScale,
                {channel->mScalingKeys[0].mValue.x,
                 channel->mScalingKeys[0].mValue.y,
                 channel->mScalingKeys[0].mValue.z});
            for (unsigned int k = 0; k < channel->mNumScalingKeys; ++k)
            {
                const aiVectorKey& key = channel->mScalingKeys[k];
                scales.push_back({
                    {"t", clipSeconds(key.mTime, ticks)},
                    {"v", nlohmann::json::array({
                        key.mValue.x * scaleFactor.x,
                        key.mValue.y * scaleFactor.y,
                        key.mValue.z * scaleFactor.z,
                    })},
                });
            }
            }
            if (!positions.empty())
            {
                track["positions"] = std::move(positions);
            }
            if (!rotations.empty())
            {
                track["rotations"] = std::move(rotations);
            }
            if (!scales.empty())
            {
                track["scales"] = std::move(scales);
            }
            tracks.push_back(std::move(track));
        }
        json["tracks"] = std::move(tracks);
        json["events"] = nlohmann::json::array();
        // Blend shape weights over time become parameter tracks, by the shapes' names: what
        // an ExpressionRig on the character follows. A shape that stays at 0 has no track.
        nlohmann::json parameters = nlohmann::json::array();
        std::vector<std::string> seenShapes;
        for (unsigned int c = 0; c < anim->mNumMorphMeshChannels; ++c)
        {
            const aiMeshMorphAnim* channel = anim->mMorphMeshChannels ? anim->mMorphMeshChannels[c] : nullptr;
            if (!channel || channel->mNumKeys == 0 || !channel->mKeys || !animated->mRootNode)
            {
                continue;
            }
            std::string nodeName = channel->mName.C_Str();
            if (const std::size_t star = nodeName.find('*'); star != std::string::npos)
            {
                nodeName.resize(star);
            }
            // The node of that name that has a mesh with shapes: a bone may have the same
            // name as the mesh it moves. (Assimp is loaded at run time, so its own FindNode
            // is not there to call.)
            const aiMesh* shaped = nullptr;
            std::vector<const aiNode*> pending{animated->mRootNode};
            while (!pending.empty() && !shaped)
            {
                const aiNode* at = pending.back();
                pending.pop_back();
                if (nodeName == at->mName.C_Str())
                {
                    for (unsigned int m = 0; m < at->mNumMeshes && !shaped; ++m)
                    {
                        const aiMesh* candidate = animated->mMeshes[at->mMeshes[m]];
                        if (candidate && candidate->mNumAnimMeshes > 0)
                        {
                            shaped = candidate;
                        }
                    }
                }
                for (unsigned int n = 0; n < at->mNumChildren; ++n)
                {
                    if (at->mChildren[n])
                    {
                        pending.push_back(at->mChildren[n]);
                    }
                }
            }
            if (!shaped)
            {
                continue;
            }
            for (unsigned int s = 0; s < shaped->mNumAnimMeshes; ++s)
            {
                const std::string shapeName = shaped->mAnimMeshes[s] ? shaped->mAnimMeshes[s]->mName.C_Str() : "";
                if (shapeName.empty() || std::find(seenShapes.begin(), seenShapes.end(), shapeName) != seenShapes.end())
                {
                    continue;
                }
                nlohmann::json keys = nlohmann::json::array();
                double largest = 0.0;
                for (unsigned int k = 0; k < channel->mNumKeys; ++k)
                {
                    const aiMeshMorphKey& key = channel->mKeys[k];
                    for (unsigned int v = 0; v < key.mNumValuesAndWeights; ++v)
                    {
                        if (key.mValues[v] == s)
                        {
                            largest = std::max(largest, std::abs(key.mWeights[v]));
                            keys.push_back({{"t", clipSeconds(key.mTime, ticks)}, {"v", key.mWeights[v]}});
                        }
                    }
                }
                if (keys.empty() || largest < 1.0e-5)
                {
                    continue;
                }
                seenShapes.push_back(shapeName);
                parameters.push_back({{"name", shapeName}, {"keys", std::move(keys)}});
            }
        }
        if (!parameters.empty())
        {
            json["parameters"] = std::move(parameters);
        }

        const std::string fileName = request.meshId
 + "_" + sanitizeClipName(anim->mName.C_Str(), a) + ".mhclip";
        const std::filesystem::path clipPath = meshPath.parent_path() / fileName;
        std::error_code ec;
        std::filesystem::create_directories(clipPath.parent_path(), ec);
        std::ofstream file(clipPath, std::ios::trunc);
        if (!file)
        {
            appendNote(result.warning, "Clips", "Could not write " + fileName);
            continue;
        }
        file << json.dump(2);
        mh::invalidateAnimationClip(clipPath);
        std::string relative = projectRelativeUtf8(request.contentDir, clipPath);
        if (relative.empty())
        {
            relative = fileName;
        }
        result.clipFiles.push_back(std::move(relative));
    }

    api.releaseImport(animated);
    return true;
}

bool meshHasTriangles(const aiMesh* mesh)
{
    if (!mesh)
    {
        return false;
    }
    if (mesh->mPrimitiveTypes != 0 && (mesh->mPrimitiveTypes & aiPrimitiveType_TRIANGLE) == 0)
    {
        return false;
    }
    for (unsigned int face = 0; face < mesh->mNumFaces; ++face)
    {
        if (mesh->mFaces[face].mNumIndices == 3)
        {
            return true;
        }
    }
    return false;
}

bool nodeHasTriangles(const aiScene* scene, const aiNode* node)
{
    if (!scene || !node)
    {
        return false;
    }
    for (unsigned int i = 0; i < node->mNumMeshes; ++i)
    {
        const unsigned int index = node->mMeshes[i];
        if (index < scene->mNumMeshes && meshHasTriangles(scene->mMeshes[index]))
        {
            return true;
        }
    }
    return false;
}

bool subtreeHasTriangles(const aiScene* scene, const aiNode* node)
{
    if (!node)
    {
        return false;
    }
    if (nodeHasTriangles(scene, node))
    {
        return true;
    }
    for (unsigned int i = 0; i < node->mNumChildren; ++i)
    {
        if (subtreeHasTriangles(scene, node->mChildren[i]))
        {
            return true;
        }
    }
    return false;
}

int countTriangleNodes(const aiScene* scene, const aiNode* node)
{
    if (!node)
    {
        return 0;
    }
    int count = nodeHasTriangles(scene, node) ? 1 : 0;
    for (unsigned int i = 0; i < node->mNumChildren; ++i)
    {
        count += countTriangleNodes(scene, node->mChildren[i]);
    }
    return count;
}

const aiNode* findNodeByPath(const aiNode* root, const std::string& path)
{
    if (!root)
    {
        return nullptr;
    }
    if (path.empty() || path == ".")
    {
        return root;
    }
    const aiNode* current = root;
    std::size_t start = 0;
    while (start <= path.size())
    {
        const std::size_t slash = path.find('/', start);
        const std::string name = path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        const aiNode* next = nullptr;
        for (unsigned int i = 0; i < current->mNumChildren; ++i)
        {
            const aiNode* child = current->mChildren[i];
            if (child && child->mName.C_Str() == name)
            {
                next = child;
                break;
            }
        }
        if (!next)
        {
            return nullptr;
        }
        current = next;
        if (slash == std::string::npos)
        {
            break;
        }
        start = slash + 1;
    }
    return current;
}

mh::vector3 transformPoint(const mh::Matrix4& matrix, const mh::vector3& point)
{
    return {
        matrix.m[0] * point.x + matrix.m[4] * point.y + matrix.m[8] * point.z + matrix.m[12],
        matrix.m[1] * point.x + matrix.m[5] * point.y + matrix.m[9] * point.z + matrix.m[13],
        matrix.m[2] * point.x + matrix.m[6] * point.y + matrix.m[10] * point.z + matrix.m[14],
    };
}

void appendNodeTriangles(
    const aiScene* scene,
    const aiNode* node,
    ModelAxis axis,
    float scale,
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    const aiMaterial*& firstMaterial,
    int materialFilter,
    std::vector<std::uint8_t>* keepNormal = nullptr)
{
    if (!scene || !node)
    {
        return;
    }
    const float baked = scale > 0.f ? scale : 1.f;
    for (unsigned int n = 0; n < node->mNumMeshes; ++n)
    {
        const unsigned int index = node->mMeshes[n];
        if (index >= scene->mNumMeshes)
        {
            continue;
        }
        const aiMesh* mesh = scene->mMeshes[index];
        if (!meshHasTriangles(mesh))
        {
            continue;
        }
        if (materialFilter >= 0 && mesh->mMaterialIndex != static_cast<unsigned int>(materialFilter))
        {
            continue;
        }
        if (!firstMaterial && mesh->mMaterialIndex < scene->mNumMaterials)
        {
            firstMaterial = scene->mMaterials[mesh->mMaterialIndex];
        }
        const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
        vertices.reserve(vertices.size() + mesh->mNumVertices);
        for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
        {
            mh::Vertex vertex{};
            vertex.position = toEngine(mesh->mVertices[i], axis) * baked;
            if (mesh->HasTextureCoords(0))
            {
                vertex.texCoord = {mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y};
            }
            readVertexColor(mesh, i, vertex);
            const bool fileNormal = readFileNormal(mesh, i, axis, vertex.normal);
            if (keepNormal)
            {
                keepNormal->push_back(fileNormal ? 1 : 0);
            }
            if (mesh->HasTangentsAndBitangents())
            {
                vertex.tangent = toEngine(mesh->mTangents[i], axis);
                const mh::vector3 bitangent = toEngine(mesh->mBitangents[i], axis);
                const mh::vector3 crossed = mh::cross(vertex.normal, vertex.tangent);
                vertex.bitangentSign = (mh::dot(crossed, bitangent) < 0.f) ? -1.f : 1.f;
            }
            else
            {
                vertex.tangent = {1.f, 0.f, 0.f};
                vertex.bitangentSign = 1.f;
            }
            vertices.push_back(vertex);
        }
        for (unsigned int f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3)
            {
                continue;
            }
            indices.push_back(base + face.mIndices[0]);
            indices.push_back(base + face.mIndices[1]);
            indices.push_back(base + face.mIndices[2]);
        }
    }
}

std::string sanitizeNodeId(const std::string& raw)
{
    std::string name;
    name.reserve(raw.size());
    for (unsigned char c : raw)
    {
        if (std::isalnum(c) || c == '_' || c == '-')
        {
            name.push_back(static_cast<char>(c));
        }
        else if (!name.empty() && name.back() != '_')
        {
            name.push_back('_');
        }
    }
    while (!name.empty() && (name.back() == '_' || name.back() == '-'))
    {
        name.pop_back();
    }
    if (name.empty())
    {
        name = "Part";
    }
    return name;
}

std::string uniquePartName(const std::vector<ImportedPart>& parts, int parent, const std::string& base)
{
    auto taken = [&](const std::string& candidate) {
        for (const ImportedPart& part : parts)
        {
            if (part.parent == parent && part.name == candidate)
            {
                return true;
            }
        }
        return false;
    };
    if (!taken(base))
    {
        return base;
    }
    for (int i = 2; i < 10000; ++i)
    {
        const std::string candidate = base + "_" + std::to_string(i);
        if (!taken(candidate))
        {
            return candidate;
        }
    }
    return base + "_x";
}

void cookImportTextures(
    AssimpDll& api,
    const ModelImportRequest& request,
    const aiScene* scene,
    const aiMaterial* firstMaterial,
    const std::filesystem::path& meshPath,
    std::vector<std::filesystem::path>& createdFiles,
    ModelImportResult& result)
{
    if (!firstMaterial || !request.extractMaps || !scene)
    {
        return;
    }
    const std::filesystem::path cookedDir = meshPath.parent_path();
    const std::filesystem::path albedoDest = request.albedoOutput.empty()
        ? cookedDir / pathFromUtf8(request.meshId + "_albedo.png")
        : request.albedoOutput;
    const std::filesystem::path normalDest = request.normalOutput.empty()
        ? cookedDir / pathFromUtf8(request.meshId + "_normal.png")
        : request.normalOutput;
    const std::filesystem::path modelDir = request.modelPath.parent_path();

    auto cookStored = [&](const std::filesystem::path& source,
                          const std::filesystem::path& dest,
                          mh::ColorSpace space,
                          const char* label,
                          std::string& fileOut,
                          std::string& sourceOut) -> bool {
        if (source.empty())
        {
            return false;
        }
        std::error_code ec;
        if (!std::filesystem::is_regular_file(source, ec))
        {
            std::string shown = projectRelativeUtf8(request.contentDir, source);
            if (shown.empty())
            {
                shown = mh::pathToUtf8(source);
            }
            appendNote(result.warning, label, "Source file is missing: " + shown);
            return true;
        }
        std::string error;
        if (!cookImageFile(source, dest, space, false, error))
        {
            appendNote(result.warning, label, error.empty() ? "Could not cook texture" : error);
            return true;
        }
        fileOut = cookedRelative(request.contentDir, dest);
        sourceOut = projectRelativeUtf8(request.contentDir, source);
        if (sourceOut.empty())
        {
            sourceOut = mh::pathToUtf8(source);
        }
        if (request.archiveSource)
        {
            createdFiles.push_back(dest);
        }
        return true;
    };

    auto pullType = [&](aiTextureType type,
                        const std::filesystem::path& dest,
                        mh::ColorSpace space,
                        const char* label,
                        std::string& fileOut,
                        std::string& sourceOut) -> bool {
        const PulledTexture pulled = extractTexture(
            api,
            *scene,
            firstMaterial,
            type,
            modelDir,
            request.contentDir,
            dest,
            space,
            request.archiveSource,
            createdFiles);
        if (!pulled.warning.empty())
        {
            appendNote(result.warning, label, pulled.warning);
        }
        if (!pulled.referenced)
        {
            return false;
        }
        if (!pulled.cooked.empty())
        {
            fileOut = cookedRelative(request.contentDir, pulled.cooked);
            sourceOut = pulled.sourceRelative;
            if (request.archiveSource)
            {
                createdFiles.push_back(pulled.cooked);
            }
        }
        return true;
    };

    if (!cookStored(
            request.albedoSourceFile,
            albedoDest,
            mh::ColorSpace::sRGB,
            "Albedo",
            result.albedoFile,
            result.albedoSource))
    {
        if (!pullType(
                aiTextureType_DIFFUSE,
                albedoDest,
                mh::ColorSpace::sRGB,
                "Albedo",
                result.albedoFile,
                result.albedoSource))
        {
            pullType(
                aiTextureType_BASE_COLOR,
                albedoDest,
                mh::ColorSpace::sRGB,
                "Albedo",
                result.albedoFile,
                result.albedoSource);
        }
    }
    if (!cookStored(
            request.normalSourceFile,
            normalDest,
            mh::ColorSpace::Linear,
            "Normal",
            result.normalFile,
            result.normalSource))
    {
        if (!pullType(
                aiTextureType_NORMALS,
                normalDest,
                mh::ColorSpace::Linear,
                "Normal",
                result.normalFile,
                result.normalSource))
        {
            pullType(
                aiTextureType_NORMAL_CAMERA,
                normalDest,
                mh::ColorSpace::Linear,
                "Normal",
                result.normalFile,
                result.normalSource);
        }
    }
    if (!result.albedoFile.empty() || !result.normalFile.empty())
    {
        result.materialId = request.materialId;
    }
}

std::vector<unsigned int> nodeMaterialSlots(const aiScene* scene, const aiNode* node)
{
    std::vector<unsigned int> slots;
    if (!scene || !node)
    {
        return slots;
    }
    for (unsigned int n = 0; n < node->mNumMeshes; ++n)
    {
        const unsigned int index = node->mMeshes[n];
        if (index >= scene->mNumMeshes)
        {
            continue;
        }
        const aiMesh* mesh = scene->mMeshes[index];
        if (!meshHasTriangles(mesh))
        {
            continue;
        }
        bool seen = false;
        for (unsigned int slot : slots)
        {
            if (slot == mesh->mMaterialIndex)
            {
                seen = true;
                break;
            }
        }
        if (!seen)
        {
            slots.push_back(mesh->mMaterialIndex);
        }
    }
    return slots;
}

std::string assimpMaterialName(const AssimpDll& api, const aiMaterial* material, unsigned int index)
{
    if (material && api.getMaterialString)
    {
        aiString name;
        if (api.getMaterialString(material, AI_MATKEY_NAME, &name) == aiReturn_SUCCESS && name.length > 0)
        {
            return name.C_Str();
        }
    }
    return "Mat" + std::to_string(index);
}

float clamp01(float value)
{
    if (value < 0.f)
    {
        return 0.f;
    }
    if (value > 1.f)
    {
        return 1.f;
    }
    return value;
}

bool gltfSource(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext == ".gltf" || ext == ".glb";
}

struct GltfFactorKeys
{
    bool parsed = false;
    std::vector<char> metallic;
    std::vector<char> roughness;
};

bool readGltfJsonText(const std::filesystem::path& path, std::string& text)
{
    std::string ext = path.extension().string();
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        return false;
    }
    if (ext == ".gltf")
    {
        text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return !text.empty();
    }
    if (ext != ".glb")
    {
        return false;
    }
    unsigned char header[12]{};
    in.read(reinterpret_cast<char*>(header), 12);
    if (!in)
    {
        return false;
    }
    const std::uint32_t magic = static_cast<std::uint32_t>(header[0]) |
                                (static_cast<std::uint32_t>(header[1]) << 8) |
                                (static_cast<std::uint32_t>(header[2]) << 16) |
                                (static_cast<std::uint32_t>(header[3]) << 24);
    if (magic != 0x46546C67u)
    {
        return false;
    }
    unsigned char chunkHead[8]{};
    in.read(reinterpret_cast<char*>(chunkHead), 8);
    if (!in)
    {
        return false;
    }
    auto readU32 = [](const unsigned char* bytes) {
        return static_cast<std::uint32_t>(bytes[0]) | (static_cast<std::uint32_t>(bytes[1]) << 8) |
               (static_cast<std::uint32_t>(bytes[2]) << 16) | (static_cast<std::uint32_t>(bytes[3]) << 24);
    };
    const std::uint32_t length = readU32(chunkHead);
    const std::uint32_t type = readU32(chunkHead + 4);
    if (type != 0x4E4F534Au || length == 0 || length > 64u * 1024u * 1024u)
    {
        return false;
    }
    text.resize(length);
    in.read(text.data(), static_cast<std::streamsize>(length));
    return static_cast<bool>(in);
}

void loadGltfFactorKeys(const std::filesystem::path& path, GltfFactorKeys& keys)
{
    keys = {};
    std::string text;
    if (!readGltfJsonText(path, text))
    {
        return;
    }
    nlohmann::json doc;
    try
    {
        doc = nlohmann::json::parse(text);
    }
    catch (const nlohmann::json::exception&)
    {
        return;
    }
    if (!doc.is_object() || !doc.contains("materials") || !doc["materials"].is_array())
    {
        return;
    }
    keys.parsed = true;
    for (const nlohmann::json& material : doc["materials"])
    {
        bool metal = false;
        bool rough = false;
        if (material.is_object() && material.contains("pbrMetallicRoughness") &&
            material["pbrMetallicRoughness"].is_object())
        {
            const nlohmann::json& pbr = material["pbrMetallicRoughness"];
            metal = pbr.contains("metallicFactor");
            rough = pbr.contains("roughnessFactor");
        }
        keys.metallic.push_back(metal ? 1 : 0);
        keys.roughness.push_back(rough ? 1 : 0);
    }
}

bool materialTwoSided(const AssimpDll& api, const aiMaterial* material)
{
    if (!material || !api.getMaterialProperty)
    {
        return false;
    }
    const aiMaterialProperty* prop = nullptr;
    if (api.getMaterialProperty(material, AI_MATKEY_TWOSIDED, &prop) != aiReturn_SUCCESS || !prop || !prop->mData)
    {
        return false;
    }
    if (prop->mType == aiPTI_Integer && prop->mDataLength >= sizeof(int))
    {
        int value = 0;
        std::memcpy(&value, prop->mData, sizeof(int));
        return value != 0;
    }
    if (prop->mType == aiPTI_Buffer && prop->mDataLength >= 1)
    {
        return prop->mData[0] != 0;
    }
    return false;
}

bool splitMetalRoughImage(
    const std::filesystem::path& source,
    const std::filesystem::path* metalDest,
    const std::filesystem::path& roughDest,
    float metalScale,
    float roughScale,
    std::string& error)
{
    mh::Image image;
    if (!mh::loadImage(source, image, mh::ColorSpace::Linear) || image.empty())
    {
        error = "Could not read the metallic-roughness map";
        return false;
    }
    const std::size_t count =
        static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height);
    if (image.pixels.size() < count * 4)
    {
        error = "Metallic-roughness map is short";
        return false;
    }
    auto storeChannel = [](mh::Image& out, std::size_t offset, float value) {
        float clamped = value;
        if (clamped < 0.f)
        {
            clamped = 0.f;
        }
        if (clamped > 1.f)
        {
            clamped = 1.f;
        }
        const int quantized = static_cast<int>(std::lround(clamped * 255.f));
        const auto byte = static_cast<std::uint8_t>(quantized < 0 ? 0 : (quantized > 255 ? 255 : quantized));
        out.pixels[offset] = byte;
        out.pixels[offset + 1] = byte;
        out.pixels[offset + 2] = byte;
        out.pixels[offset + 3] = 255;
    };
    mh::Image rough = image;
    rough.format = mh::PixelFormat::RGBA8Unorm;
    mh::Image metal;
    if (metalDest)
    {
        metal = image;
        metal.format = mh::PixelFormat::RGBA8Unorm;
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::size_t offset = i * 4;
        const float blue = static_cast<float>(image.pixels[offset + 2]) / 255.f;
        const float green = static_cast<float>(image.pixels[offset + 1]) / 255.f;
        storeChannel(rough, offset, green * roughScale);
        if (metalDest)
        {
            storeChannel(metal, offset, blue * metalScale);
        }
    }
    if (metalDest && !mh::saveImage(*metalDest, metal))
    {
        error = "Could not write the metallic map";
        return false;
    }
    if (!mh::saveImage(roughDest, rough))
    {
        if (metalDest)
        {
            std::error_code removeEc;
            std::filesystem::remove(*metalDest, removeEc);
        }
        error = "Could not write the roughness map";
        return false;
    }
    return true;
}

void readAssimpShading(const AssimpDll& api, const aiMaterial* material, ImportedMaterial& imported)
{
    if (!material)
    {
        return;
    }
    if (api.getMaterialColor)
    {
        aiColor4D color{1.f, 1.f, 1.f, 1.f};
        if (api.getMaterialColor(material, AI_MATKEY_COLOR_DIFFUSE, &color) == aiReturn_SUCCESS)
        {
            const bool tint = color.r > 1.0e-4f || color.g > 1.0e-4f || color.b > 1.0e-4f;
            if (tint || imported.albedoFile.empty())
            {
                imported.albedoColor[0] = clamp01(color.r);
                imported.albedoColor[1] = clamp01(color.g);
                imported.albedoColor[2] = clamp01(color.b);
            }
        }
    }
    if (!api.getMaterialFloatArray)
    {
        return;
    }
    float opacity = 1.f;
    unsigned int count = 1;
    if (api.getMaterialFloatArray(material, AI_MATKEY_OPACITY, &opacity, &count) == aiReturn_SUCCESS &&
        opacity < 0.999f)
    {
        imported.transparent = true;
        imported.opacity = clamp01(opacity);
    }
    float metallic = 0.f;
    count = 1;
    if (api.getMaterialFloatArray(material, AI_MATKEY_METALLIC_FACTOR, &metallic, &count) == aiReturn_SUCCESS)
    {
        imported.metallic = clamp01(metallic);
    }
    float roughness = 0.5f;
    count = 1;
    if (api.getMaterialFloatArray(material, AI_MATKEY_ROUGHNESS_FACTOR, &roughness, &count) == aiReturn_SUCCESS)
    {
        imported.roughness = clamp01(roughness);
    }
}

void decorateGltfMaterial(
    AssimpDll& api,
    const ModelImportRequest& request,
    const aiScene* scene,
    const aiMaterial* material,
    unsigned int slot,
    const std::filesystem::path& meshPath,
    const std::string& stem,
    const GltfFactorKeys& keys,
    std::vector<std::filesystem::path>& createdFiles,
    ImportedMaterial& imported,
    std::string& warning)
{
    if (!gltfSource(request.modelPath) || !material || !scene)
    {
        return;
    }
    bool metalAuthored = true;
    bool roughAuthored = true;
    if (keys.parsed && slot < keys.metallic.size() && slot < keys.roughness.size())
    {
        metalAuthored = keys.metallic[slot] != 0;
        roughAuthored = keys.roughness[slot] != 0;
    }
    // No metallicFactor and no map stays dielectric. A map with no factor uses the
    // glTF default, 1, once the map is known to exist.
    if (!metalAuthored)
    {
        imported.metallic = 0.f;
    }
    const float roughScale = roughAuthored ? imported.roughness : 1.f;

    const std::filesystem::path cookedDir = meshPath.parent_path();
    const std::filesystem::path tempMap = cookedDir / pathFromUtf8(stem + "_mr.png");
    const std::filesystem::path metalDest = cookedDir / pathFromUtf8(stem + "_metallic.png");
    const std::filesystem::path roughDest = cookedDir / pathFromUtf8(stem + "_roughness.png");
    const PulledTexture pulled = extractTexture(
        api,
        *scene,
        material,
        aiTextureType_UNKNOWN,
        request.modelPath.parent_path(),
        request.contentDir,
        tempMap,
        mh::ColorSpace::Linear,
        request.archiveSource,
        createdFiles);
    if (!pulled.warning.empty())
    {
        appendNote(warning, "Metallic", pulled.warning);
    }
    if (pulled.referenced && !pulled.cooked.empty())
    {
        std::string error;
        const float metalScale = metalAuthored ? imported.metallic : 1.f;
        const std::filesystem::path* metalOut = metalScale > 0.f ? &metalDest : nullptr;
        if (!splitMetalRoughImage(tempMap, metalOut, roughDest, metalScale, roughScale, error))
        {
            appendNote(warning, "Metallic", error.empty() ? "Could not split the metallic-roughness map" : error);
        }
        else
        {
            if (metalOut)
            {
                if (!metalAuthored)
                {
                    imported.metallic = 1.f;
                }
                imported.metallicFile = cookedRelative(request.contentDir, metalDest);
                if (request.archiveSource)
                {
                    createdFiles.push_back(metalDest);
                }
            }
            imported.roughnessFile = cookedRelative(request.contentDir, roughDest);
            if (request.archiveSource)
            {
                createdFiles.push_back(roughDest);
            }
        }
        std::error_code removeEc;
        std::filesystem::remove(tempMap, removeEc);
    }
    else if (pulled.referenced)
    {
        std::error_code removeEc;
        std::filesystem::remove(tempMap, removeEc);
    }

    if (api.getMaterialString)
    {
        aiString mode;
        if (api.getMaterialString(material, AI_MATKEY_GLTF_ALPHAMODE, &mode) == aiReturn_SUCCESS && mode.length > 0)
        {
            std::string text = mode.C_Str();
            for (char& c : text)
            {
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            }
            if (text == "mask")
            {
                imported.cutout = true;
            }
        }
    }
    if (api.getMaterialFloatArray)
    {
        float cutoff = 0.5f;
        unsigned int count = 1;
        if (api.getMaterialFloatArray(material, AI_MATKEY_GLTF_ALPHACUTOFF, &cutoff, &count) == aiReturn_SUCCESS)
        {
            imported.alphaCutoff = clamp01(cutoff);
        }
    }
    imported.doubleSided = materialTwoSided(api, material);
}

void assignHierarchyMaterials(
    AssimpDll& api,
    const ModelImportRequest& request,
    const aiScene* scene,
    const std::filesystem::path& meshPath,
    std::vector<std::filesystem::path>& createdFiles,
    ModelImportResult& result)
{
    if (!request.extractMaps || !scene)
    {
        return;
    }
    GltfFactorKeys factorKeys;
    if (gltfSource(request.modelPath))
    {
        loadGltfFactorKeys(request.modelPath, factorKeys);
        if (!factorKeys.parsed)
        {
            appendNote(result.warning, "Material", "Could not read glTF factor keys");
        }
    }

    auto taken = [&](const std::string& id) {
        for (const ImportedPart& part : result.parts)
        {
            if (part.meshId == id)
            {
                return true;
            }
        }
        for (const ImportedMaterial& material : result.materials)
        {
            if (material.id == id)
            {
                return true;
            }
        }
        return false;
    };

    struct Made
    {
        int slot = -1;
        std::string id;
    };
    std::vector<Made> made;
    for (ImportedPart& part : result.parts)
    {
        if (part.meshId.empty() || part.sourceMaterial < 0)
        {
            continue;
        }
        std::string id;
        for (const Made& item : made)
        {
            if (item.slot == part.sourceMaterial)
            {
                id = item.id;
                break;
            }
        }
        if (id.empty())
        {
            const auto slot = static_cast<unsigned int>(part.sourceMaterial);
            const aiMaterial* material = slot < scene->mNumMaterials ? scene->mMaterials[slot] : nullptr;
            if (!material)
            {
                continue;
            }
            const std::string rawName = assimpMaterialName(api, material, slot);
            std::string stem = request.meshId + "_" + sanitizeNodeId(rawName);
            id = stem + "_mat";
            for (int i = 2; taken(id) && i < 10000; ++i)
            {
                stem = request.meshId + "_" + sanitizeNodeId(rawName) + "_" + std::to_string(i);
                id = stem + "_mat";
            }

            ModelImportRequest one = request;
            one.meshId = stem;
            one.materialId = id;
            one.albedoOutput.clear();
            one.normalOutput.clear();
            one.albedoSourceFile.clear();
            one.normalSourceFile.clear();
            ModelImportResult cooked;
            cookImportTextures(api, one, scene, material, meshPath, createdFiles, cooked);
            if (!cooked.warning.empty())
            {
                if (!result.warning.empty())
                {
                    result.warning += " ";
                }
                result.warning += cooked.warning;
            }

            ImportedMaterial imported;
            imported.id = id;
            imported.albedoFile = cooked.albedoFile;
            imported.normalFile = cooked.normalFile;
            imported.albedoSource = cooked.albedoSource;
            imported.normalSource = cooked.normalSource;
            readAssimpShading(api, material, imported);
            decorateGltfMaterial(
                api,
                request,
                scene,
                material,
                slot,
                meshPath,
                stem,
                factorKeys,
                createdFiles,
                imported,
                result.warning);
            result.materials.push_back(std::move(imported));
            made.push_back(Made{part.sourceMaterial, id});
        }
        part.materialId = id;
    }

    if (!result.materials.empty())
    {
        result.materialId = result.materials.front().id;
        result.albedoFile = result.materials.front().albedoFile;
        result.normalFile = result.materials.front().normalFile;
        result.albedoSource = result.materials.front().albedoSource;
        result.normalSource = result.materials.front().normalSource;
        if (result.albedoFile.empty() && result.normalFile.empty())
        {
            for (const ImportedMaterial& material : result.materials)
            {
                if (material.albedoFile.empty() && material.normalFile.empty())
                {
                    continue;
                }
                result.albedoFile = material.albedoFile;
                result.normalFile = material.normalFile;
                result.albedoSource = material.albedoSource;
                result.normalSource = material.normalSource;
                break;
            }
        }
    }
}

ModelImportResult cookAssimpHierarchy(
    AssimpDll& api, const ModelImportRequest& request, const aiScene* scene)
{
    ModelImportResult result;
    if (!scene || !scene->mRootNode)
    {
        result.error = "Assimp import failed";
        return result;
    }

    float maxAbs = 0.f;
    const auto measure = [&](auto&& self, const aiNode* node, const mh::Matrix4& parent) -> void {
        if (!node)
        {
            return;
        }
        const mh::Matrix4 world = parent * fromAssimpMatrix(node->mTransformation, false, request.axis, 1.f);
        for (unsigned int n = 0; n < node->mNumMeshes; ++n)
        {
            const unsigned int index = node->mMeshes[n];
            if (index >= scene->mNumMeshes)
            {
                continue;
            }
            const aiMesh* mesh = scene->mMeshes[index];
            if (!meshHasTriangles(mesh))
            {
                continue;
            }
            for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
            {
                const mh::vector3 point = transformPoint(world, toEngine(mesh->mVertices[i], request.axis));
                maxAbs = std::max(maxAbs, std::fabs(point.x));
                maxAbs = std::max(maxAbs, std::fabs(point.y));
                maxAbs = std::max(maxAbs, std::fabs(point.z));
            }
        }
        for (unsigned int i = 0; i < node->mNumChildren; ++i)
        {
            self(self, node->mChildren[i], world);
        }
    };
    measure(measure, scene->mRootNode, mh::Matrix4::identity());

    float bakedScale = request.scale > 0.f ? request.scale : 1.f;
    if (request.fitOversized)
    {
        bakedScale = reasonableImportScale(maxAbs);
    }
    result.importScale = bakedScale;

    struct Kept
    {
        const aiNode* node = nullptr;
        int parent = -1;
    };
    std::vector<Kept> kept;
    const auto collect = [&](auto&& self, const aiNode* node, int parent) -> void {
        if (!node || !subtreeHasTriangles(scene, node))
        {
            return;
        }
        const int index = static_cast<int>(kept.size());
        kept.push_back(Kept{node, parent});
        for (unsigned int i = 0; i < node->mNumChildren; ++i)
        {
            self(self, node->mChildren[i], index);
        }
    };
    collect(collect, scene->mRootNode, -1);
    if (kept.size() < 2)
    {
        result.error = "Model file had no separate pieces";
        return result;
    }

    std::vector<std::filesystem::path> createdFiles;
    const aiMaterial* firstMaterial = nullptr;
    std::filesystem::path firstMeshPath;
    std::string usedMeshIds;
    auto meshIdTaken = [&](const std::string& id) {
        return usedMeshIds.find("|" + id + "|") != std::string::npos;
    };
    auto failWrite = [&]() {
        std::error_code ec;
        for (const std::filesystem::path& created : createdFiles)
        {
            std::filesystem::remove(created, ec);
        }
        result = ModelImportResult{};
        result.error = "Failed to write cooked mesh";
    };
    auto writeMesh = [&](ImportedPart& dest, const aiNode* node, int materialFilter, const std::string& rawMeshId) -> bool {
        std::string meshId = rawMeshId;
        if (meshIdTaken(meshId))
        {
            for (int i = 2; i < 10000 && meshIdTaken(meshId); ++i)
            {
                meshId = rawMeshId + "_" + std::to_string(i);
            }
        }
        usedMeshIds += "|" + meshId + "|";
        std::vector<mh::Vertex> vertices;
        std::vector<std::uint32_t> indices;
        std::vector<std::uint8_t> keepNormal;
        appendNodeTriangles(
            scene, node, request.axis, bakedScale, vertices, indices, firstMaterial, materialFilter, &keepNormal);
        mh::recalculateMeshBasis(vertices, indices, keepNormal);
        const std::filesystem::path meshPath = projectCookedPath(request.contentDir, meshId + ".mhmesh");
        {
            std::error_code dirEc;
            std::filesystem::create_directories(meshPath.parent_path(), dirEc);
        }
        if (vertices.empty() || indices.empty() || !writeCookedMesh(meshPath, meshId, vertices, indices, nullptr))
        {
            return false;
        }
        if (request.archiveSource)
        {
            createdFiles.push_back(meshPath);
        }
        if (firstMeshPath.empty())
        {
            firstMeshPath = meshPath;
        }
        dest.meshId = meshId;
        dest.meshFile = projectRelativeUtf8(request.contentDir, meshPath);
        if (dest.meshFile.empty())
        {
            dest.meshFile = genericUtf8Path(meshPath.filename());
        }
        dest.sourceMaterial = materialFilter;
        return true;
    };

    std::vector<int> keptToPart(kept.size(), -1);
    for (std::size_t k = 0; k < kept.size(); ++k)
    {
        const Kept& item = kept[k];
        ImportedPart part;
        part.parent = item.parent < 0 ? -1 : keptToPart[static_cast<std::size_t>(item.parent)];
        const std::string rawName = item.node->mName.C_Str();
        if (part.parent < 0)
        {
            part.name = request.meshId.empty() ? sanitizeNodeId(rawName) : request.meshId;
            part.sourceNode = ".";
        }
        else
        {
            part.name = uniquePartName(result.parts, part.parent, sanitizeNodeId(rawName));
            part.sourceNode = nodePathFromRoot(scene->mRootNode, item.node);
            if (part.sourceNode.empty())
            {
                part.sourceNode = ".";
            }
        }
        mh::vector3 position;
        mh::quaternion rotation;
        mh::vector3 scale{1.f, 1.f, 1.f};
        const mh::Matrix4 local = fromAssimpMatrix(item.node->mTransformation, false, request.axis, bakedScale);
        decomposeBind(local, position, rotation, scale);
        part.position[0] = position.x;
        part.position[1] = position.y;
        part.position[2] = position.z;
        part.rotation[0] = rotation.x;
        part.rotation[1] = rotation.y;
        part.rotation[2] = rotation.z;
        part.rotation[3] = rotation.w;
        part.scale[0] = scale.x;
        part.scale[1] = scale.y;
        part.scale[2] = scale.z;

        const std::vector<unsigned int> slots = nodeMaterialSlots(scene, item.node);
        if (slots.size() > 1)
        {
            result.parts.push_back(part);
            const int self = static_cast<int>(result.parts.size()) - 1;
            keptToPart[k] = self;
            for (unsigned int slot : slots)
            {
                ImportedPart child;
                child.parent = self;
                child.sourceNode = part.sourceNode;
                const aiMaterial* material = slot < scene->mNumMaterials ? scene->mMaterials[slot] : nullptr;
                const std::string matName = assimpMaterialName(api, material, slot);
                child.name = uniquePartName(result.parts, self, sanitizeNodeId(matName));
                const std::string meshId =
                    request.meshId + "_" + sanitizeNodeId(rawName) + "_" + sanitizeNodeId(matName);
                if (!writeMesh(child, item.node, static_cast<int>(slot), meshId))
                {
                    failWrite();
                    return result;
                }
                result.parts.push_back(std::move(child));
            }
            continue;
        }

        if (slots.size() == 1)
        {
            const std::string meshId = request.meshId + "_" + sanitizeNodeId(rawName);
            if (!writeMesh(part, item.node, static_cast<int>(slots[0]), meshId))
            {
                failWrite();
                return result;
            }
        }
        result.parts.push_back(std::move(part));
        keptToPart[k] = static_cast<int>(result.parts.size()) - 1;
    }

    if (firstMeshPath.empty())
    {
        result.error = "Model file had no triangle mesh";
        return result;
    }

    assignHierarchyMaterials(api, request, scene, firstMeshPath, createdFiles, result);

    if (request.archiveSource)
    {
        std::string archived;
        std::string archiveError;
        if (!archiveProjectSource(
                request.contentDir, request.modelPath, request.modelPath.filename(), archived, archiveError))
        {
            std::error_code ec;
            for (const std::filesystem::path& created : createdFiles)
            {
                std::filesystem::remove(created, ec);
            }
            const std::string warning = result.warning;
            result = ModelImportResult{};
            result.error = archiveError.empty() ? "Could not keep the original in Source" : archiveError;
            if (!warning.empty())
            {
                result.error += " (" + warning + ")";
            }
            return result;
        }
        result.sourceFile = archived;
    }

    result.meshId = request.meshId;
    result.meshFile = result.parts.front().meshFile;
    for (const ImportedPart& part : result.parts)
    {
        if (!part.meshFile.empty())
        {
            result.meshFile = part.meshFile;
            break;
        }
    }
    mh::logInfo("Imported %s as %zu pieces", request.meshId.c_str(), result.parts.size());
    if (!result.warning.empty())
    {
        mh::logError("%s", result.warning.c_str());
    }
    result.ok = true;
    return result;
}

void appendBakedTriangles(
    const aiScene* scene,
    ModelAxis axis,
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    const aiMaterial*& firstMaterial,
    std::vector<std::uint8_t>* keepNormal = nullptr)
{
    if (!scene)
    {
        return;
    }
    for (unsigned int m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        if (!mesh || mesh->mPrimitiveTypes != 0 && (mesh->mPrimitiveTypes & aiPrimitiveType_TRIANGLE) == 0)
        {
            continue;
        }
        if (!firstMaterial && mesh->mMaterialIndex < scene->mNumMaterials)
        {
            firstMaterial = scene->mMaterials[mesh->mMaterialIndex];
        }

        const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
        vertices.reserve(vertices.size() + mesh->mNumVertices);
        for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
        {
            mh::Vertex vertex{};
            vertex.position = toEngine(mesh->mVertices[i], axis);
            if (mesh->HasTextureCoords(0))
            {
                vertex.texCoord = {mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y};
            }
            readVertexColor(mesh, i, vertex);
            const bool fileNormal = readFileNormal(mesh, i, axis, vertex.normal);
            if (keepNormal)
            {
                keepNormal->push_back(fileNormal ? 1 : 0);
            }
            if (mesh->HasTangentsAndBitangents())
            {
                vertex.tangent = toEngine(mesh->mTangents[i], axis);
                const mh::vector3 bitangent = toEngine(mesh->mBitangents[i], axis);
                const mh::vector3 crossed = mh::cross(vertex.normal, vertex.tangent);
                vertex.bitangentSign = (mh::dot(crossed, bitangent) < 0.f) ? -1.f : 1.f;
            }
            else
            {
                vertex.tangent = {1.f, 0.f, 0.f};
                vertex.bitangentSign = 1.f;
            }
            vertices.push_back(vertex);
        }

        for (unsigned int f = 0; f < mesh->mNumFaces; ++f)
        {
            const aiFace& face = mesh->mFaces[f];
            if (face.mNumIndices != 3)
            {
                continue;
            }
            indices.push_back(base + face.mIndices[0]);
            indices.push_back(base + face.mIndices[1]);
            indices.push_back(base + face.mIndices[2]);
        }
    }
}

struct BakedMaterialSpan
{
    unsigned int material = 0;
    std::uint32_t indexOffset = 0;
    std::uint32_t indexCount = 0;
};

bool assimpMeshTriangles(const aiMesh* mesh)
{
    return mesh && (mesh->mPrimitiveTypes == 0 || (mesh->mPrimitiveTypes & aiPrimitiveType_TRIANGLE) != 0);
}

void appendAssimpMesh(
    const aiMesh* mesh,
    ModelAxis axis,
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    std::vector<std::uint8_t>* keepNormal = nullptr)
{
    if (!assimpMeshTriangles(mesh))
    {
        return;
    }
    const std::uint32_t base = static_cast<std::uint32_t>(vertices.size());
    vertices.reserve(vertices.size() + mesh->mNumVertices);
    for (unsigned int i = 0; i < mesh->mNumVertices; ++i)
    {
        mh::Vertex vertex{};
        vertex.position = toEngine(mesh->mVertices[i], axis);
        if (mesh->HasTextureCoords(0))
        {
            vertex.texCoord = {mesh->mTextureCoords[0][i].x, mesh->mTextureCoords[0][i].y};
        }
        readVertexColor(mesh, i, vertex);
        const bool fileNormal = readFileNormal(mesh, i, axis, vertex.normal);
        if (keepNormal)
        {
            keepNormal->push_back(fileNormal ? 1 : 0);
        }
        if (mesh->HasTangentsAndBitangents())
        {
            vertex.tangent = toEngine(mesh->mTangents[i], axis);
            const mh::vector3 bitangent = toEngine(mesh->mBitangents[i], axis);
            const mh::vector3 crossed = mh::cross(vertex.normal, vertex.tangent);
            vertex.bitangentSign = (mh::dot(crossed, bitangent) < 0.f) ? -1.f : 1.f;
        }
        else
        {
            vertex.tangent = {1.f, 0.f, 0.f};
            vertex.bitangentSign = 1.f;
        }
        vertices.push_back(vertex);
    }
    for (unsigned int f = 0; f < mesh->mNumFaces; ++f)
    {
        const aiFace& face = mesh->mFaces[f];
        if (face.mNumIndices != 3)
        {
            continue;
        }
        indices.push_back(base + face.mIndices[0]);
        indices.push_back(base + face.mIndices[1]);
        indices.push_back(base + face.mIndices[2]);
    }
}

void appendBakedByMaterial(
    const aiScene* scene,
    ModelAxis axis,
    std::vector<mh::Vertex>& vertices,
    std::vector<std::uint32_t>& indices,
    std::vector<BakedMaterialSpan>& spans,
    std::vector<std::uint8_t>* keepNormal = nullptr)
{
    vertices.clear();
    indices.clear();
    spans.clear();
    if (keepNormal)
    {
        keepNormal->clear();
    }
    if (!scene)
    {
        return;
    }
    std::vector<unsigned int> order;
    for (unsigned int m = 0; m < scene->mNumMeshes; ++m)
    {
        const aiMesh* mesh = scene->mMeshes[m];
        if (!assimpMeshTriangles(mesh))
        {
            continue;
        }
        bool seen = false;
        for (unsigned int existing : order)
        {
            if (existing == mesh->mMaterialIndex)
            {
                seen = true;
                break;
            }
        }
        if (!seen)
        {
            order.push_back(mesh->mMaterialIndex);
        }
    }
    for (unsigned int material : order)
    {
        BakedMaterialSpan span;
        span.material = material;
        span.indexOffset = static_cast<std::uint32_t>(indices.size());
        for (unsigned int m = 0; m < scene->mNumMeshes; ++m)
        {
            const aiMesh* mesh = scene->mMeshes[m];
            if (!mesh || mesh->mMaterialIndex != material)
            {
                continue;
            }
            appendAssimpMesh(mesh, axis, vertices, indices, keepNormal);
        }
        span.indexCount = static_cast<std::uint32_t>(indices.size()) - span.indexOffset;
        if (span.indexCount > 0)
        {
            spans.push_back(span);
        }
    }
}

// Copies the listed ranges into one mesh. The skeleton is copied whole; the bindings are
// cut down to the ones the copied vertices use, and the joints renumbered to match.
bool takeSkinnedPieces(
    const std::vector<mh::Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const mh::MeshSkin& skin,
    const std::vector<SkinPiece>& pieces,
    std::vector<mh::Vertex>& outVerts,
    std::vector<std::uint32_t>& outIndices,
    mh::MeshSkin& outSkin)
{
    outVerts.clear();
    outIndices.clear();
    outSkin = {};
    outSkin.nodes = skin.nodes;
    outSkin.bindings = skin.bindings;
    for (const SkinPiece& piece : pieces)
    {
        if (piece.vertexCount == 0 || piece.indexCount == 0)
        {
            continue;
        }
        const std::size_t vertEnd = static_cast<std::size_t>(piece.vertexBegin) + piece.vertexCount;
        const std::size_t indexEnd = static_cast<std::size_t>(piece.indexBegin) + piece.indexCount;
        if (vertEnd > vertices.size() || indexEnd > indices.size())
        {
            continue;
        }
        const auto base = static_cast<std::uint32_t>(outVerts.size());
        outVerts.insert(
            outVerts.end(),
            vertices.begin() + static_cast<std::ptrdiff_t>(piece.vertexBegin),
            vertices.begin() + static_cast<std::ptrdiff_t>(vertEnd));
        for (std::uint32_t i = piece.indexBegin; i + 2 < piece.indexBegin + piece.indexCount; i += 3)
        {
            const std::uint32_t a = indices[i];
            const std::uint32_t b = indices[i + 1];
            const std::uint32_t c = indices[i + 2];
            const std::uint32_t end = piece.vertexBegin + piece.vertexCount;
            if (a < piece.vertexBegin || b < piece.vertexBegin || c < piece.vertexBegin || a >= end || b >= end ||
                c >= end)
            {
                continue;
            }
            outIndices.push_back(base + (a - piece.vertexBegin));
            outIndices.push_back(base + (b - piece.vertexBegin));
            outIndices.push_back(base + (c - piece.vertexBegin));
        }
        outSkin.joints.resize(outVerts.size() * 4, 0xffff);
        outSkin.weights.resize(outVerts.size() * 4, 0.f);
        for (std::uint32_t v = 0; v < piece.vertexCount; ++v)
        {
            const std::size_t from = (static_cast<std::size_t>(piece.vertexBegin) + v) * 4;
            const std::size_t to = (static_cast<std::size_t>(base) + v) * 4;
            for (int slot = 0; slot < 4; ++slot)
            {
                if (from + static_cast<std::size_t>(slot) >= skin.joints.size() ||
                    from + static_cast<std::size_t>(slot) >= skin.weights.size())
                {
                    break;
                }
                outSkin.joints[to + static_cast<std::size_t>(slot)] = skin.joints[from + static_cast<std::size_t>(slot)];
                outSkin.weights[to + static_cast<std::size_t>(slot)] = skin.weights[from + static_cast<std::size_t>(slot)];
            }
        }
    }
    // The list above is the whole character's: one binding per bone per mesh of the file.
    // A piece keeps the ones its vertices use, or a piece of a model with many meshes
    // points past the 128 bones the draw path takes.
    mh::compactMeshSkin(outSkin);
    return !outVerts.empty() && !outIndices.empty() && !outSkin.bindings.empty();
}

// The character's blend shapes (g_cookMorphs) for the mesh takeSkinnedPieces makes of
// these pieces: the shapes that move a vertex of them, renumbered as it renumbers.
std::vector<mh::MeshMorph> sliceCookMorphs(const std::vector<SkinPiece>& pieces, std::size_t vertexTotal, std::size_t indexTotal)
{
    std::vector<mh::MeshMorph> sliced;
    for (const mh::MeshMorph& whole : g_cookMorphs)
    {
        mh::MeshMorph morph;
        morph.name = whole.name;
        std::uint32_t base = 0;
        for (const SkinPiece& piece : pieces)
        {
            if (piece.vertexCount == 0 || piece.indexCount == 0)
            {
                continue;
            }
            if (static_cast<std::size_t>(piece.vertexBegin) + piece.vertexCount > vertexTotal ||
                static_cast<std::size_t>(piece.indexBegin) + piece.indexCount > indexTotal)
            {
                continue;
            }
            for (std::size_t i = 0; i < whole.vertices.size(); ++i)
            {
                const std::uint32_t vertex = whole.vertices[i];
                if (vertex >= piece.vertexBegin && vertex < piece.vertexBegin + piece.vertexCount)
                {
                    morph.vertices.push_back(base + (vertex - piece.vertexBegin));
                    morph.positions.push_back(whole.positions[i]);
                    morph.normals.push_back(whole.normals[i]);
                }
            }
            base += piece.vertexCount;
        }
        if (!morph.vertices.empty())
        {
            sliced.push_back(std::move(morph));
        }
    }
    return sliced;
}

// Vertices are already in the space the skin offsets expect, so each piece
// keeps an identity transform. A real local matrix would apply the pose twice.
bool writeSkinnedPieces(
    const ModelImportRequest& request,
    const std::vector<mh::Vertex>& vertices,
    const std::vector<std::uint32_t>& indices,
    const mh::MeshSkin& skin,
    const std::vector<SkinPiece>& pieces,
    std::filesystem::path& firstMesh,
    std::vector<std::filesystem::path>& createdFiles,
    ModelImportResult& result)
{
    std::unordered_map<std::string, int> pathOwner;
    for (int i = 0; i < static_cast<int>(pieces.size()); ++i)
    {
        const std::string key = pieces[static_cast<std::size_t>(i)].path.empty()
                                    ? std::string(".")
                                    : pieces[static_cast<std::size_t>(i)].path;
        pathOwner.emplace(key, i);
    }

    std::vector<int> order;
    std::vector<char> ready(pieces.size(), 0);
    bool progressed = true;
    while (progressed)
    {
        progressed = false;
        for (int i = 0; i < static_cast<int>(pieces.size()); ++i)
        {
            if (ready[static_cast<std::size_t>(i)])
            {
                continue;
            }
            const std::string& parent = pieces[static_cast<std::size_t>(i)].parentPath;
            const auto owner = parent.empty() ? pathOwner.end() : pathOwner.find(parent);
            const bool parentIsPiece = owner != pathOwner.end() && owner->second != i;
            if (parentIsPiece && !ready[static_cast<std::size_t>(owner->second)])
            {
                continue;
            }
            ready[static_cast<std::size_t>(i)] = 1;
            order.push_back(i);
            progressed = true;
        }
    }
    for (int i = 0; i < static_cast<int>(pieces.size()); ++i)
    {
        if (!ready[static_cast<std::size_t>(i)])
        {
            order.push_back(i);
        }
    }

    ImportedPart root;
    root.name = request.meshId.empty() ? std::string("Model") : request.meshId;
    root.sourceNode = ".";
    root.parent = -1;
    root.rotation[3] = 1.f;
    root.scale[0] = 1.f;
    root.scale[1] = 1.f;
    root.scale[2] = 1.f;
    result.parts.push_back(root);

    std::unordered_map<int, int> piecePart;
    std::vector<std::filesystem::path> written;
    auto fail = [&]() {
        std::error_code ec;
        for (const std::filesystem::path& path : written)
        {
            std::filesystem::remove(path, ec);
        }
        result.parts.clear();
        result.error = "Failed to write cooked mesh";
        result.ok = false;
    };
    auto meshIdTaken = [&](const std::string& id) {
        if (id == request.meshId)
        {
            return true;
        }
        for (const ImportedPart& part : result.parts)
        {
            if (part.meshId == id)
            {
                return true;
            }
        }
        return false;
    };

    int writtenCount = 0;
    for (int index : order)
    {
        const SkinPiece& piece = pieces[static_cast<std::size_t>(index)];
        std::vector<SkinPiece> one{piece};
        std::vector<mh::Vertex> partVerts;
        std::vector<std::uint32_t> partIndices;
        mh::MeshSkin partSkin;
        if (!takeSkinnedPieces(vertices, indices, skin, one, partVerts, partIndices, partSkin))
        {
            continue;
        }

        int parentPart = 0;
        if (!piece.parentPath.empty())
        {
            const auto owner = pathOwner.find(piece.parentPath);
            if (owner != pathOwner.end())
            {
                const auto placed = piecePart.find(owner->second);
                if (placed != piecePart.end())
                {
                    parentPart = placed->second;
                }
            }
        }

        const std::string rawName = piece.name.empty() ? std::string("Mesh") : piece.name;
        std::string meshId = request.meshId + "_" + sanitizeNodeId(rawName);
        if (meshIdTaken(meshId))
        {
            for (int n = 2; n < 10000 && meshIdTaken(meshId); ++n)
            {
                meshId = request.meshId + "_" + sanitizeNodeId(rawName) + "_" + std::to_string(n);
            }
        }
        const std::filesystem::path meshPath = projectCookedPath(request.contentDir, meshId + ".mhmesh");
        {
            std::error_code dirEc;
            std::filesystem::create_directories(meshPath.parent_path(), dirEc);
        }
        written.push_back(meshPath);
        g_pendingMorphs = sliceCookMorphs(one, vertices.size(), indices.size());
        if (!writeCookedMesh(meshPath, meshId, partVerts, partIndices, &partSkin))
        {
            fail();
            return false;
        }
        if (request.archiveSource)
        {
            createdFiles.push_back(meshPath);
        }

        ImportedPart part;
        part.parent = parentPart;
        part.name = uniquePartName(result.parts, parentPart, sanitizeNodeId(rawName));
        part.sourceNode = piece.path.empty() ? std::string(".") : piece.path;
        part.sourceMaterial = piece.material;
        part.meshId = meshId;
        part.meshFile = projectRelativeUtf8(request.contentDir, meshPath);
        if (part.meshFile.empty())
        {
            part.meshFile = genericUtf8Path(meshPath.filename());
        }
        part.rotation[3] = 1.f;
        part.scale[0] = 1.f;
        part.scale[1] = 1.f;
        part.scale[2] = 1.f;
        result.parts.push_back(std::move(part));
        piecePart[index] = static_cast<int>(result.parts.size()) - 1;
        if (firstMesh.empty())
        {
            firstMesh = meshPath;
        }
        ++writtenCount;
    }

    if (writtenCount == 0 || firstMesh.empty())
    {
        fail();
        return false;
    }
    result.meshId = request.meshId;
    result.meshFile = projectRelativeUtf8(request.contentDir, firstMesh);
    if (result.meshFile.empty())
    {
        result.meshFile = genericUtf8Path(firstMesh.filename());
    }
    result.skinned = true;
    return true;
}

} // namespace

ModelImportResult importModelFile(const ModelImportRequest& request)
{
    if (blendFileExtension(request.modelPath))
    {
        return importBlendFile(request);
    }

    ModelImportResult result;
    AssimpDll api;
    if (!bindAssimp(api))
    {
        result.error = "Could not load Assimp DLL next to Editor.exe";
        return result;
    }

    // No aiProcess_GenSmoothNormals: HasNormals has to say whether the file brought normals
    // (readFileNormal). A mesh without them is smoothed by recalculateMeshBasis.
    constexpr unsigned int flagsFlat = aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
                                       aiProcess_CalcTangentSpace | aiProcess_PreTransformVertices |
                                       aiProcess_FlipUVs | aiProcess_ImproveCacheLocality;
    constexpr unsigned int flagsKeep = aiProcess_Triangulate | aiProcess_JoinIdenticalVertices |
                                       aiProcess_CalcTangentSpace | aiProcess_FlipUVs |
                                       aiProcess_ImproveCacheLocality;

    const std::string pathUtf8 = mh::pathToUtf8(request.modelPath);
    const aiScene* scene = api.importFile(pathUtf8.c_str(), flagsKeep);
    if (!scene || !scene->mRootNode)
    {
        result.error = (api.getErrorString && api.getErrorString()) ? api.getErrorString() : "Assimp import failed";
        closeAssimp(api);
        return result;
    }

    // The second import bakes one mesh, pretransformed.
    const bool oneNode = !request.sourceNode.empty();
    const bool flatten =
        !oneNode && (sceneHasBones(scene) || countTriangleNodes(scene, scene->mRootNode) <= 1);
    if (flatten)
    {
        api.releaseImport(scene);
        scene = api.importFile(pathUtf8.c_str(), flagsFlat);
        if (!scene || !scene->mRootNode)
        {
            result.error = (api.getErrorString && api.getErrorString()) ? api.getErrorString() : "Assimp import failed";
            closeAssimp(api);
            return result;
        }
    }
    else if (!oneNode)
    {
        ModelImportResult hierarchy = cookAssimpHierarchy(api, request, scene);
        api.releaseImport(scene);
        closeAssimp(api);
        return hierarchy;
    }

    std::vector<mh::Vertex> vertices;
    std::vector<std::uint8_t> keepNormal;
    std::vector<std::uint32_t> indices;
    const aiMaterial* firstMaterial = nullptr;
    bool skinPiece = false;

    if (oneNode)
    {
        const aiNode* node = findNodeByPath(scene->mRootNode, request.sourceNode);
        if (!node)
        {
            result.error = "source_node_missing";
            api.releaseImport(scene);
            closeAssimp(api);
            return result;
        }
        if (sceneHasBones(scene))
        {
            // The bind-pose check needs the whole pretransformed mesh, same as a fresh import.
            skinPiece = true;
            const aiScene* flat = api.importFile(pathUtf8.c_str(), flagsFlat);
            if (!flat || !flat->mRootNode)
            {
                result.error =
                    (api.getErrorString && api.getErrorString()) ? api.getErrorString() : "Assimp import failed";
                if (flat)
                {
                    api.releaseImport(flat);
                }
                api.releaseImport(scene);
                closeAssimp(api);
                return result;
            }
            appendBakedTriangles(flat, request.axis, vertices, indices, firstMaterial, &keepNormal);
            api.releaseImport(flat);
        }
        else
        {
            appendNodeTriangles(
                scene, node, request.axis, 1.f, vertices, indices, firstMaterial, request.sourceMaterial, &keepNormal);
        }
    }
    else
    {
        appendBakedTriangles(scene, request.axis, vertices, indices, firstMaterial, &keepNormal);
    }

    float bakedScale = request.scale > 0.f ? request.scale : 1.f;
    if (request.fitOversized)
    {
        float maxAbs = 0.f;
        for (const mh::Vertex& vertex : vertices)
        {
            maxAbs = std::max(maxAbs, std::fabs(vertex.position.x));
            maxAbs = std::max(maxAbs, std::fabs(vertex.position.y));
            maxAbs = std::max(maxAbs, std::fabs(vertex.position.z));
        }
        bakedScale = reasonableImportScale(maxAbs);
    }
    result.importScale = bakedScale;
    if (std::fabs(bakedScale - 1.f) > 1.0e-6f)
    {
        for (mh::Vertex& vertex : vertices)
        {
            vertex.position = vertex.position * bakedScale;
        }
    }

    mh::recalculateMeshBasis(vertices, indices, keepNormal);

    mh::MeshSkin skin;
    std::string skinWarning;
    std::vector<SkinPiece> pieces;
    g_cookMorphs.clear();
    if ((!oneNode || skinPiece) &&
        tryCookSkin(api, request, bakedScale, vertices, indices, skin, skinWarning, &pieces))
    {
        result.skinned = true;
        if (!skinWarning.empty())
        {
            appendNote(result.warning, "Skin", skinWarning);
        }
    }
    else if (skinPiece)
    {
        result.error = skinWarning.empty() ? "Could not build the skin" : skinWarning;
        api.releaseImport(scene);
        closeAssimp(api);
        return result;
    }
    else if (!skinWarning.empty())
    {
        appendNote(result.warning, "Skin", skinWarning);
    }

    if (skinPiece)
    {
        std::vector<SkinPiece> matched;
        for (const SkinPiece& piece : pieces)
        {
            const std::string path = piece.path.empty() ? std::string(".") : piece.path;
            if (path != request.sourceNode)
            {
                continue;
            }
            if (request.sourceMaterial >= 0 && piece.material != request.sourceMaterial)
            {
                continue;
            }
            matched.push_back(piece);
        }
        std::vector<mh::Vertex> slicedVerts;
        std::vector<std::uint32_t> slicedIndices;
        mh::MeshSkin slicedSkin;
        if (matched.empty() ||
            !takeSkinnedPieces(vertices, indices, skin, matched, slicedVerts, slicedIndices, slicedSkin))
        {
            result.error = "source_node_missing";
            api.releaseImport(scene);
            closeAssimp(api);
            return result;
        }
        g_cookMorphs = sliceCookMorphs(matched, vertices.size(), indices.size());
        vertices = std::move(slicedVerts);
        indices = std::move(slicedIndices);
        skin = std::move(slicedSkin);
        pieces.clear();
    }

    std::vector<BakedMaterialSpan> bakedSpans;
    if (!result.skinned && !oneNode && request.extractMaps)
    {
        std::vector<mh::Vertex> grouped;
        std::vector<std::uint32_t> groupedIndices;
        std::vector<BakedMaterialSpan> spans;
        std::vector<std::uint8_t> groupedKeep;
        appendBakedByMaterial(scene, request.axis, grouped, groupedIndices, spans, &groupedKeep);
        if (spans.size() > 1 && !grouped.empty() && !groupedIndices.empty())
        {
            if (std::fabs(bakedScale - 1.f) > 1.0e-6f)
            {
                for (mh::Vertex& vertex : grouped)
                {
                    vertex.position = vertex.position * bakedScale;
                }
            }
            mh::recalculateMeshBasis(grouped, groupedIndices, groupedKeep);
            vertices = std::move(grouped);
            indices = std::move(groupedIndices);
            bakedSpans = std::move(spans);
        }
    }

    if (vertices.empty() || indices.empty())
    {
        result.error = oneNode ? "Node has no mesh" : "Model file had no triangle mesh";
        api.releaseImport(scene);
        closeAssimp(api);
        return result;
    }

    std::vector<std::filesystem::path> createdFiles;
    bool wroteParts = false;
    std::filesystem::path meshPath;
    // Every skinned character is placed as a tree with its bones, also one made of a single
    // mesh: without bone nodes nothing can hang from its head or
    // hand, and an Animator has nothing to move.
    if (result.skinned && !pieces.empty() && request.meshOutput.empty() && request.sourceNode.empty())
    {
        if (!writeSkinnedPieces(request, vertices, indices, skin, pieces, meshPath, createdFiles, result))
        {
            api.releaseImport(scene);
            closeAssimp(api);
            return result;
        }
        wroteParts = true;
    }
    if (!wroteParts)
    {
        const std::string meshFile = request.meshId + ".mhmesh";
        meshPath = request.meshOutput.empty() ? projectCookedPath(request.contentDir, meshFile) : request.meshOutput;
        {
            std::error_code dirEc;
            std::filesystem::create_directories(meshPath.parent_path(), dirEc);
        }
        std::vector<mh::SubMesh> subMeshes;
        const std::vector<mh::SubMesh>* spanArg = nullptr;
        if (bakedSpans.size() > 1)
        {
            subMeshes.reserve(bakedSpans.size());
            for (const BakedMaterialSpan& span : bakedSpans)
            {
                mh::SubMesh sub;
                sub.material = "mat" + std::to_string(span.material);
                sub.indexOffset = span.indexOffset;
                sub.indexCount = span.indexCount;
                subMeshes.push_back(sub);
            }
            spanArg = &subMeshes;
        }
        g_pendingMorphs.clear();
        if (result.skinned)
        {
            g_pendingMorphs = g_cookMorphs;
        }
        if (!writeCookedMesh(meshPath, request.meshId, vertices, indices, result.skinned ? &skin : nullptr, spanArg))
        {
            result.error = "Failed to write cooked mesh";
            api.releaseImport(scene);
            closeAssimp(api);
            return result;
        }
        if (request.archiveSource)
        {
            createdFiles.push_back(meshPath);
        }
        result.meshId = request.meshId;
        result.meshFile = projectRelativeUtf8(request.contentDir, meshPath);
        if (result.meshFile.empty())
        {
            result.meshFile = genericUtf8Path(meshPath.filename());
        }
    }

    auto discardAttempt = [&]() {
        std::error_code ec;
        for (const std::filesystem::path& created : createdFiles)
        {
            std::filesystem::remove(created, ec);
        }
    };

    if (wroteParts)
    {
        assignHierarchyMaterials(api, request, scene, meshPath, createdFiles, result);
    }
    else if (bakedSpans.size() > 1)
    {
        std::vector<ImportedPart> temps;
        temps.reserve(bakedSpans.size());
        for (const BakedMaterialSpan& span : bakedSpans)
        {
            ImportedPart part;
            part.meshId = result.meshId;
            part.meshFile = result.meshFile;
            part.sourceMaterial = static_cast<int>(span.material);
            part.rotation[3] = 1.f;
            part.scale[0] = 1.f;
            part.scale[1] = 1.f;
            part.scale[2] = 1.f;
            temps.push_back(std::move(part));
        }
        result.parts = std::move(temps);
        assignHierarchyMaterials(api, request, scene, meshPath, createdFiles, result);
        std::vector<std::string> ids;
        ids.reserve(result.parts.size());
        for (const ImportedPart& part : result.parts)
        {
            if (!part.materialId.empty())
            {
                ids.push_back(part.materialId);
            }
        }
        ImportedPart placed;
        placed.name = request.meshId.empty() ? std::string("Model") : request.meshId;
        placed.meshId = result.meshId;
        placed.meshFile = result.meshFile;
        placed.materialId = ids.empty() ? std::string{} : ids.front();
        placed.materialIds = std::move(ids);
        placed.rotation[3] = 1.f;
        placed.scale[0] = 1.f;
        placed.scale[1] = 1.f;
        placed.scale[2] = 1.f;
        result.parts.clear();
        result.parts.push_back(std::move(placed));
    }
    else
    {
        cookImportTextures(api, request, scene, firstMaterial, meshPath, createdFiles, result);
        if (request.extractMaps && firstMaterial && gltfSource(request.modelPath))
        {
            unsigned int slot = 0;
            for (unsigned int i = 0; i < scene->mNumMaterials; ++i)
            {
                if (scene->mMaterials[i] == firstMaterial)
                {
                    slot = i;
                    break;
                }
            }
            ImportedMaterial imported;
            imported.albedoFile = result.albedoFile;
            imported.normalFile = result.normalFile;
            imported.albedoSource = result.albedoSource;
            imported.normalSource = result.normalSource;
            readAssimpShading(api, firstMaterial, imported);
            GltfFactorKeys factorKeys;
            loadGltfFactorKeys(request.modelPath, factorKeys);
            if (!factorKeys.parsed)
            {
                appendNote(result.warning, "Material", "Could not read glTF factor keys");
            }
            decorateGltfMaterial(
                api,
                request,
                scene,
                firstMaterial,
                slot,
                meshPath,
                request.meshId,
                factorKeys,
                createdFiles,
                imported,
                result.warning);
            if (result.materialId.empty())
            {
                result.materialId = request.materialId;
            }
            imported.id = result.materialId;
            result.cutout = imported.cutout;
            result.alphaCutoff = imported.alphaCutoff;
            result.doubleSided = imported.doubleSided;
            result.metallicFile = imported.metallicFile;
            result.roughnessFile = imported.roughnessFile;
            result.materials.push_back(std::move(imported));
        }
    }

    if (request.archiveSource)
    {
        std::string archived;
        std::string archiveError;
        if (!archiveProjectSource(
                request.contentDir, request.modelPath, request.modelPath.filename(), archived, archiveError))
        {
            discardAttempt();
            result.error = archiveError.empty() ? "Could not keep the original in Source" : archiveError;
            if (!result.warning.empty())
            {
                result.error += " (" + result.warning + ")";
            }
            api.releaseImport(scene);
            closeAssimp(api);
            return result;
        }
        result.sourceFile = archived;
    }

    if (!oneNode && !writeImportedClips(api, request, bakedScale, meshPath, result))
    {
        appendNote(result.warning, "Clips", "Could not read animation clips");
    }

    mh::logInfo(
        "Imported %s (%zu verts, %zu indices, %zu clips)",
        result.meshFile.c_str(),
        vertices.size(),
        indices.size(),
        result.clipFiles.size());
    if (!result.warning.empty())
    {
        mh::logError("%s", result.warning.c_str());
    }

    api.releaseImport(scene);
    closeAssimp(api);
    result.ok = true;
    return result;
}

#endif // Windows or Linux
