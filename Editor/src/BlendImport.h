#pragma once

#include <filesystem>
#include <string>
#include <vector>

// Blender is Z-up. FBX and other files are left Y-up; rotating those tips the mesh.
enum class ModelAxis
{
    Yup,
    BlenderZUp,
};

// One cooked material from an Assimp file. Hierarchy pieces point at these by id.
struct ImportedMaterial
{
    std::string id;
    std::string albedoFile;
    std::string normalFile;
    std::string albedoSource;
    std::string normalSource;
    float albedoColor[3]{1.f, 1.f, 1.f};
    float metallic = 0.f;
    float roughness = 0.5f;
    bool transparent = false;
    float opacity = 1.f;
    std::string metallicFile;
    std::string roughnessFile;
    bool cutout = false;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
};

// One node of an imported hierarchy. parent is an index into ModelImportResult::parts,
// or -1 for the root. meshId is empty when the node only holds a transform.
struct ImportedPart
{
    std::string name;
    // Path under the file root. "." is the file root. Reimport cooks this node only.
    std::string sourceNode;
    int parent = -1;
    std::string meshId;
    std::string meshFile;
    // Library material for this piece. Empty when the caller passed one shared material.
    std::string materialId;
    // Flat cook of one mesh with several materials. Empty on a single-material piece.
    std::vector<std::string> materialIds;
    // Assimp material index cooked into this mesh. -1 cooks every triangle on the node.
    int sourceMaterial = -1;
    float position[3]{0.f, 0.f, 0.f};
    float rotation[4]{0.f, 0.f, 0.f, 1.f};
    float scale[3]{1.f, 1.f, 1.f};
};

struct ModelImportResult
{
    bool ok = false;
    std::string error;
    // Missing or failed maps. The mesh can still be ok; these are optional.
    std::string warning;
    std::string meshId;
    std::string meshFile;
    std::string materialId;
    // Project-relative cooked PNGs (not the filename alone).
    std::string albedoFile;
    std::string normalFile;
    // Source/... path from archiveProjectSource. Empty for embedded maps.
    std::string albedoSource;
    std::string normalSource;
    std::string metallicFile;
    std::string roughnessFile;
    bool cutout = false;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    std::string sourceFile;
    // Uniform scale baked into vertex positions. 1 leaves the cooked size unchanged.
    float importScale = 1.f;
    // Project-relative .mhclip files written beside the mesh. Empty when the model has no clips.
    std::vector<std::string> clipFiles;
    // True when the cooked mesh carries bone weights.
    bool skinned = false;
    // Set when the file has several mesh objects. Empty for one mesh.
    // A skinned character stays one library asset; these parts are its nodes.
    std::vector<ImportedPart> parts;
    // One entry per distinct Assimp material used by parts. Empty when a shared material was passed.
    std::vector<ImportedMaterial> materials;
};

// Power-of-ten scale that brings a mesh larger than 1000 units down into that range.
inline float reasonableImportScale(float maxAbsPosition)
{
    float scale = 1.f;
    while (maxAbsPosition * scale > 1000.f && scale > 1.0e-6f)
    {
        scale *= 0.1f;
    }
    return scale;
}

struct ModelImportRequest
{
    std::filesystem::path modelPath;
    std::filesystem::path contentDir;
    std::string meshId;
    std::string materialId;
    ModelAxis axis = ModelAxis::Yup;
    // First import copies the model and its external textures into Source/. Reimport does not.
    bool archiveSource = true;
    // Empty outputs use <meshId>.mhmesh and <meshId>_albedo.png / _normal.png.
    // Reimport leaves the texture outputs empty: cook must not follow the live slot.
    std::filesystem::path meshOutput;
    std::filesystem::path albedoOutput;
    std::filesystem::path normalOutput;
    // When set, cook this file and do not open the path stored inside the model.
    std::filesystem::path albedoSourceFile;
    std::filesystem::path normalSourceFile;
    // Multiplies positions after axis conversion. fitOversized replaces it when the
    // source is larger than 1000 units.
    float scale = 1.f;
    bool fitOversized = false;
    // False skips albedo and normal extraction. The caller already has a material.
    bool extractMaps = true;
    // When set, cook this node's triangles in local space. "." is the file root.
    std::string sourceNode;
    // With sourceNode, cook only triangles that use this Assimp material index.
    // -1 cooks every triangle on that node.
    int sourceMaterial = -1;
    // False leaves the file's vertex colours out: every vertex is cooked white, with alpha
    // 1. Every style multiplies the albedo by a mesh's vertex colours, and a model made for
    // another engine may keep something else there, such as masks.
    bool vertexColors = true;
};

ModelImportResult importModelFile(const ModelImportRequest& request);
