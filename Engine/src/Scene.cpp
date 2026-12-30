#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Files.h"
#include "FilesJson.h"
#include "MostlyHarmless/TextureCodec.h"

#include "MostlyHarmless/BehaviourRegistry.h"
#include "MostlyHarmless/BehaviourSystem.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Jobs.h"
#include "MostlyHarmless/Asset.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/CameraScreen.h"
#include "MostlyHarmless/CharacterController.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Decal.h"
#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Hardware.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Light.h"
#include "MostlyHarmless/LineRenderer.h"
#include "MostlyHarmless/ReactiveFog.h"
#include "MostlyHarmless/Cloth.h"
#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/LiquidSurface.h"
#include "MostlyHarmless/Puppet.h"
#include "MostlyHarmless/VideoPlayer.h"
#include "MostlyHarmless/Destructible.h"
#include "InstanceBatch.h"
#include "MostlyHarmless/Rubble.h"
#include "MostlyHarmless/MeshInstances.h"
#include "MostlyHarmless/VirtualGeometry.h"
#include "VirtualGeometryPass.h"
#include "MostlyHarmless/Navigation.h"
#include "MostlyHarmless/DungeonBuilder.h"
#include "MostlyHarmless/CityBuilder.h"
#include "MostlyHarmless/LiquidVolume.h"
#include "MostlyHarmless/Swarm.h"
#include "MostlyHarmless/Rope.h"
#include "MostlyHarmless/Joint.h"
#include "MostlyHarmless/Vehicle.h"
#include "MostlyHarmless/Ragdoll.h"
#include "MostlyHarmless/SpringBones.h"
#include "MostlyHarmless/TailAnimator.h"
#include "MostlyHarmless/Wind.h"
#include "TailFrame.h"
#include "MostlyHarmless/Lod.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/Sprite.h"
#include "MostlyHarmless/Terrain.h"
#include "MostlyHarmless/Tilemap.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiDocument.h"
#include "MostlyHarmless/VisualStyle.h"
#include "Platform.h"

#include "DecodeAhead.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <functional>
#include <atomic>
#include <chrono>
#include <map>
#include <cctype>
#include <unordered_set>
#include <cmath>
#include <memory>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <utility>
#include <vector>

namespace mh
{

// What a scene loaded with SceneLoadOptions::onDemand left on disk, and what of it was read
// since (Scene::bringMeshes, Scene::releaseMeshes).
struct SceneOnDemand
{
    struct MeshFile
    {
        std::filesystem::path path;
        std::unique_ptr<Asset> asset;
        int users = 0;
    };
    struct Picture
    {
        std::filesystem::path path;
        ColorSpace space = ColorSpace::sRGB;
        std::unique_ptr<Texture> texture;
        int users = 0;
    };
    struct Slot
    {
        std::string slot;
        std::string picture;
    };
    struct Drawn
    {
        std::string mesh; // empty: only its textures wait
        bool here = false;
        // The pictures it was counted on when it was brought, each once: the release takes
        // the same ones back, whatever the object's materials are by then.
        std::vector<Picture*> held;
    };
    // The ids that wait. Filled before the assets are read.
    std::unordered_set<std::string> waiting;
    std::unordered_map<std::string, MeshFile> meshes;    // by id
    std::unordered_map<std::string, Picture> pictures;   // by textureShareKey
    std::unordered_map<const Material*, std::vector<Slot>> materials;
    // The materials whose pictures were read to stay (Scene::keepOnDemandMaterial).
    std::unordered_set<const Material*> kept;
    // An object has its entry until it is destroyed or its node leaves the scene
    // (forgetOnDemandObject): each object here points back at this record.
    std::unordered_map<const GameObject*, Drawn> objects;
    // Something that was counted went without a release (an object destroyed): the next
    // release looks for what that left with no user.
    bool loose = false;

    SceneOnDemand() = default;
    SceneOnDemand(const SceneOnDemand&) = delete;
    SceneOnDemand& operator=(const SceneOnDemand&) = delete;
    ~SceneOnDemand()
    {
        // An object can outlive the record: one that a behaviour took off its node and holds.
        for (auto& entry : objects)
        {
            const_cast<GameObject*>(entry.first)->setOnDemandRecord(nullptr);
        }
    }
};

// The object's entry leaves the record. What it was counted on has one user fewer; the next
// release frees what has none.
void forgetOnDemandObject(SceneOnDemand& all, const GameObject& object)
{
    const auto found = all.objects.find(&object);
    if (found == all.objects.end())
    {
        return;
    }
    if (found->second.here)
    {
        if (!found->second.mesh.empty())
        {
            --all.meshes[found->second.mesh].users;
        }
        for (SceneOnDemand::Picture* picture : found->second.held)
        {
            --picture->users;
        }
        all.loose = true;
    }
    all.objects.erase(found);
    const_cast<GameObject&>(object).setOnDemandRecord(nullptr);
}

namespace
{

struct AssetCatalog
{
    // Null, unless the scene leaves files for later (SceneLoadOptions::onDemand).
    SceneOnDemand* onDemand = nullptr;
    std::unordered_map<std::string, Mesh*> meshes;
    std::unordered_map<std::string, Material*> materials;
    // The coarse form of a mesh's virtualized file, for a collider that asks for it
    // (meshCoarse); null when the mesh has none. Set by a scene that loads nodes into itself
    // (a prefab's instance). A scene being loaded has no catalog of its own yet, and gives
    // its colliders theirs once it has (Scene::load).
    std::function<Mesh*(const std::string&)> coarseMesh;

    bool hasId(const std::string& id) const
    {
        return meshes.count(id) || materials.count(id);
    }
};

struct LoadedAsset
{
    std::string id;
    std::string type;
    std::string file;
    std::string shader;
    std::string name;
    std::vector<std::pair<std::string, std::string>> textures;
    bool resident = true;
    nlohmann::json source;
};

struct PendingScene
{
    std::string name;
    SceneKind kind = SceneKind::World3d;
    SceneLighting lighting;
    bool physicsEnabled = true;
    std::string levelScript;
    nlohmann::json levelScriptFields = nlohmann::json::object();
    std::vector<ScenePoolDesc> scenePools;
    VisualStyleId visualStyle = VisualStyleId::Default;
    // globalLighting.disney.indirectBounces. -1: the file names none.
    int indirectBounces = -1;
    // virtualGeometryMemory, in megabytes.
    std::size_t virtualMemoryMb = Scene::kDefaultVirtualGeometryMemory;
    // virtualGeometryMeshOcclusion.
    bool virtualMeshOcclusion = false;
    // rubbleSolid and rubbleLayer.
    bool rubbleSolid = false;
    std::uint32_t rubbleLayer = kLayerDefault;
    // rubbleFloors.
    bool rubbleFloors = false;
    // globalLighting.grade.blendLut and .blend.
    ColorGradeBlend gradeBlend;
    // Declared before root: C++ destroys members in reverse order, so root dies first and
    // Node dtor can removeForNode while this BehaviourSystem is still alive.
    BehaviourSystem behaviours;
    std::unique_ptr<Node> root;
    std::vector<std::unique_ptr<Asset>> meshAssets;
    std::vector<std::unique_ptr<Material>> materials;
    std::vector<std::unique_ptr<Texture>> textures;
    std::unique_ptr<Material> untexturedMaterial;
    std::vector<LoadedAsset> assets;
    std::unordered_map<const Mesh*, std::string> meshIds;
    std::unordered_map<const Material*, std::string> materialIds;
    // One texture for each picture and colour space, whatever the number of materials that name
    // it: a character's pieces can have dozens of materials on one picture. By textureShareKey.
    std::unordered_map<std::string, Texture*> sharedTextures;
    std::unordered_map<std::string, std::string> shareKeys; // by imageCacheKey
    std::unique_ptr<SceneOnDemand> onDemand;
};

bool idTaken(const AssetCatalog& catalog, const PendingScene& pending, const std::string& id)
{
    if (id.empty() || catalog.hasId(id))
    {
        return true;
    }
    for (const LoadedAsset& asset : pending.assets)
    {
        if (asset.id == id)
        {
            return true;
        }
    }
    return false;
}

std::string toLower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return value;
}

bool readVec3(const nlohmann::json& json, const char* key, vector3& out)
{
    if (!json.contains(key) || !json[key].is_array() || json[key].size() < 3 ||
        !json[key][0].is_number() || !json[key][1].is_number() || !json[key][2].is_number())
    {
        return false;
    }
    out = {
        json[key][0].get<float>(),
        json[key][1].get<float>(),
        json[key][2].get<float>()};
    return true;
}

// globalLighting.grade.blendLut and .blend: the second table (ColorGrade.h). Missing is none.
void readGradeBlend(const nlohmann::json& lighting, ColorGradeBlend& blend)
{
    blend = ColorGradeBlend{};
    if (!lighting.contains("grade") || !lighting["grade"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["grade"];
    if (json.contains("blendLut") && json["blendLut"].is_string())
    {
        blend.lut = json["blendLut"].get<std::string>();
    }
    if (json.contains("blend") && json["blend"].is_number())
    {
        blend.amount = clampGradeStrength(json["blend"].get<float>());
    }
}

// globalLighting.grade. A missing object is no grade.
void readGrade(const nlohmann::json& lighting, ColorGradeSettings& grade)
{
    grade = ColorGradeSettings{};
    if (!lighting.contains("grade") || !lighting["grade"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["grade"];
    if (json.contains("lut") && json["lut"].is_string())
    {
        grade.lut = json["lut"].get<std::string>();
    }
    if (json.contains("strength") && json["strength"].is_number())
    {
        grade.strength = clampGradeStrength(json["strength"].get<float>());
    }
}

// globalLighting.softToon. A missing object or field keeps its default.
void readSoftToon(const nlohmann::json& lighting, SoftToonSettings& settings)
{
    settings = SoftToonSettings{};
    if (!lighting.contains("softToon") || !lighting["softToon"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["softToon"];
    readVec3(json, "shade", settings.shade);
    readVec3(json, "ink", settings.ink);
    const std::pair<const char*, float*> numbers[] = {
        {"threshold", &settings.threshold},
        {"edge", &settings.edge},
        {"rim", &settings.rim},
        {"line", &settings.line}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    settings = sanitizeSoftToon(settings);
}

// globalLighting.watercolor. A missing object or field keeps its default.
void readWatercolor(const nlohmann::json& lighting, WatercolorSettings& settings)
{
    settings = WatercolorSettings{};
    if (!lighting.contains("watercolor") || !lighting["watercolor"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["watercolor"];
    if (json.contains("surface") && json["surface"].is_string())
    {
        // A name that is neither of the two keeps the default.
        watercolorSurfaceFromId(json["surface"].get<std::string>().c_str(), settings.surface);
    }
    readVec3(json, "shade", settings.shade);
    readVec3(json, "ink", settings.ink);
    const std::pair<const char*, float*> numbers[] = {
        {"vignette", &settings.vignette},
        {"hatchInterval", &settings.hatchInterval},
        {"fadeDistance", &settings.fadeDistance},
        {"hatch", &settings.hatch},
        {"line", &settings.line},
        {"boil", &settings.boil},
        {"paperInterval", &settings.paperInterval}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    settings = sanitizeWatercolor(settings);
}

// globalLighting.pencil. A missing object or field keeps its default.
void readPencil(const nlohmann::json& lighting, PencilSettings& settings)
{
    settings = PencilSettings{};
    if (!lighting.contains("pencil") || !lighting["pencil"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["pencil"];
    if (json.contains("surface") && json["surface"].is_string())
    {
        // A name that is neither of the two keeps the default.
        watercolorSurfaceFromId(json["surface"].get<std::string>().c_str(), settings.surface);
    }
    if (json.contains("tones") && json["tones"].is_number())
    {
        settings.tones = static_cast<int>(json["tones"].get<float>());
    }
    readVec3(json, "shade", settings.shade);
    readVec3(json, "ink", settings.ink);
    const std::pair<const char*, float*> numbers[] = {
        {"line", &settings.line},
        {"boil", &settings.boil},
        {"redrawInterval", &settings.redrawInterval},
        {"fadeDistance", &settings.fadeDistance},
        {"clouds", &settings.clouds}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    settings = sanitizePencil(settings);
}

// globalLighting.toon. A missing object or field keeps its default.
void readToon(const nlohmann::json& lighting, ToonSettings& settings)
{
    settings = ToonSettings{};
    if (!lighting.contains("toon") || !lighting["toon"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["toon"];
    readVec3(json, "shade", settings.shade);
    const std::pair<const char*, float*> numbers[] = {
        {"litThreshold", &settings.litThreshold},
        {"midThreshold", &settings.midThreshold},
        {"midTone", &settings.midTone},
        {"brightness", &settings.brightness},
        {"highlight", &settings.highlight},
        {"rim", &settings.rim},
        {"highlightSize", &settings.highlightSize},
        {"rimWidth", &settings.rimWidth}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    settings = sanitizeToon(settings);
}

// globalLighting.comic. A missing object or field keeps its default.
void readComic(const nlohmann::json& lighting, ComicSettings& settings)
{
    settings = ComicSettings{};
    if (!lighting.contains("comic") || !lighting["comic"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["comic"];
    readVec3(json, "shade", settings.shade);
    readVec3(json, "ink", settings.ink);
    const std::pair<const char*, float*> numbers[] = {
        {"threshold", &settings.threshold},
        {"line", &settings.line},
        {"detail", &settings.detail},
        {"highlight", &settings.highlight},
        {"highlightSize", &settings.highlightSize},
        {"inkFadeStart", &settings.inkFadeStart},
        {"inkFadeEnd", &settings.inkFadeEnd},
        {"halftone", &settings.halftone},
        {"halftoneSize", &settings.halftoneSize}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    if (json.contains("lineRelative") && json["lineRelative"].is_boolean())
    {
        settings.lineRelative = json["lineRelative"].get<bool>();
    }
    settings = sanitizeComic(settings);
}

// globalLighting.disney.indirectBounces, rounded and clamped to 0..4. A missing object or
// field, or one that is not a number, is -1: the scene names none.
int readIndirectBounces(const nlohmann::json& lighting)
{
    if (!lighting.contains("disney") || !lighting["disney"].is_object())
    {
        return -1;
    }
    const nlohmann::json& json = lighting["disney"];
    if (!json.contains("indirectBounces") || !json["indirectBounces"].is_number())
    {
        return -1;
    }
    const double raw = json["indirectBounces"].get<double>();
    if (!std::isfinite(raw))
    {
        return -1;
    }
    return clampIndirectBounces(static_cast<int>(raw >= 0.0 ? raw + 0.5 : raw - 0.5));
}

// globalLighting.fog. A missing object leaves the fog off; a missing field keeps its
// default, and "enabled" defaults to true as for the sky.
void readFog(const nlohmann::json& lighting, FogSettings& fog)
{
    fog = FogSettings{};
    if (!lighting.contains("fog") || !lighting["fog"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["fog"];
    fog.enabled = json.contains("enabled") && json["enabled"].is_boolean() ? json["enabled"].get<bool>() : true;
    if (json.contains("mode") && json["mode"].is_string())
    {
        // A name that is none of the four keeps the default.
        fogModeFromId(json["mode"].get<std::string>().c_str(), fog.mode);
    }
    readVec3(json, "color", fog.color);
    if (json.contains("skyColor") && json["skyColor"].is_boolean())
    {
        fog.skyColor = json["skyColor"].get<bool>();
    }
    const std::pair<const char*, float*> numbers[] = {
        {"density", &fog.density},
        {"start", &fog.start},
        {"end", &fog.end},
        {"height", &fog.height},
        {"heightFalloff", &fog.heightFalloff},
        {"maxOpacity", &fog.maxOpacity},
        {"sunGlow", &fog.sunGlow},
        {"sunGlowFocus", &fog.sunGlowFocus},
        {"shadow", &fog.shadow},
        {"lightGlow", &fog.lightGlow}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    fog = sanitizeFog(fog);
}

// globalLighting.lightShafts. A missing object leaves them off; a missing field keeps its
// default, and "enabled" defaults to true as for the fog.
void readLightShafts(const nlohmann::json& lighting, LightShaftSettings& shafts)
{
    shafts = LightShaftSettings{};
    if (!lighting.contains("lightShafts") || !lighting["lightShafts"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["lightShafts"];
    shafts.enabled = json.contains("enabled") && json["enabled"].is_boolean() ? json["enabled"].get<bool>() : true;
    const std::pair<const char*, float*> numbers[] = {
        {"intensity", &shafts.intensity},
        {"density", &shafts.density},
        {"distance", &shafts.distance},
        {"anisotropy", &shafts.anisotropy}};
    for (const auto& entry : numbers)
    {
        if (json.contains(entry.first) && json[entry.first].is_number())
        {
            *entry.second = json[entry.first].get<float>();
        }
    }
    shafts = sanitizeLightShafts(shafts);
}

// globalLighting.sky. A missing object leaves the sky off with its default colours.
void readSky(const nlohmann::json& lighting, SkySettings& sky)
{
    sky = SkySettings{};
    if (!lighting.contains("sky") || !lighting["sky"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["sky"];
    sky.enabled = json.value("enabled", true);
    readVec3(json, "zenith", sky.zenith);
    readVec3(json, "horizon", sky.horizon);
    readVec3(json, "ground", sky.ground);
    if (json.contains("intensity") && json["intensity"].is_number())
    {
        sky.intensity = std::max(0.f, json["intensity"].get<float>());
    }
    if (json.contains("ambientIntensity") && json["ambientIntensity"].is_number())
    {
        sky.ambientIntensity = std::max(0.f, json["ambientIntensity"].get<float>());
    }
    if (json.contains("sunSize") && json["sunSize"].is_number())
    {
        sky.sunSize = std::clamp(json["sunSize"].get<float>(), 0.f, 45.f);
    }
    if (json.contains("occlusion") && json["occlusion"].is_boolean())
    {
        sky.occlusion = json["occlusion"].get<bool>();
    }
}

// globalLighting.sky's picture: "panorama", or "faces" keyed by skyFaceName, and "rotation".
void readSkyImage(const nlohmann::json& lighting, SkyImageSettings& image)
{
    image = SkyImageSettings{};
    if (!lighting.contains("sky") || !lighting["sky"].is_object())
    {
        return;
    }
    const nlohmann::json& json = lighting["sky"];
    if (json.contains("panorama") && json["panorama"].is_string())
    {
        image.panorama = json["panorama"].get<std::string>();
    }
    if (json.contains("faces") && json["faces"].is_object())
    {
        const nlohmann::json& faces = json["faces"];
        for (int face = 0; face < kSkyFaceCount; ++face)
        {
            const char* name = skyFaceName(face);
            if (faces.contains(name) && faces[name].is_string())
            {
                image.faces[face] = faces[name].get<std::string>();
            }
        }
    }
    if (json.contains("rotation") && json["rotation"].is_number())
    {
        const float rotation = json["rotation"].get<float>();
        image.rotation = std::isfinite(rotation) ? rotation : 0.f;
    }
}

ColorSpace colorSpaceForSlot(const std::string& slot, const std::string& shader = {})
{
    return materialTextureColorSpace(slot.c_str(), shader.c_str());
}

// True when the compressed copy of this material texture is what the GPU should get. The
// renderer must sample BC7. With the image gone the copy is the texture, whatever the
// project setting says: that is a project the editor compressed. With the image still
// there, the project must ask for compression and the copy must have been made from that
// image, so a replaced image is not shadowed. Reads only the copy's header.
bool compressedTextureReady(RenderSystem& renderSystem, const std::filesystem::path& texturePath, ColorSpace space)
{
    return renderSystem.supportsCompressedTextures() && compressedCopyReady(texturePath, space);
}

// A compressed copy that was read, as a texture. Null when the GPU refuses it.
std::unique_ptr<Texture> createTextureOfCopy(
    RenderSystem& renderSystem,
    const std::filesystem::path& texturePath,
    const CompressedImage& compressed)
{
    auto texture = renderSystem.createCompressedTexture(compressed);
    if (texture)
    {
        logInfo(
            "Loaded compressed texture %s (%dx%d, %zu levels)",
            pathToUtf8(texturePath).c_str(),
            compressed.width,
            compressed.height,
            compressed.levels.size());
    }
    return texture;
}

// The compressed copy as a texture, or null to make the caller decode the image.
std::unique_ptr<Texture> createCompressedMaterialTexture(
    RenderSystem& renderSystem,
    const std::filesystem::path& texturePath,
    ColorSpace space)
{
    if (!compressedTextureReady(renderSystem, texturePath, space))
    {
        return nullptr;
    }
    CompressedImage compressed;
    if (!loadCompressedImage(compressedTexturePath(texturePath, space), compressed))
    {
        return nullptr;
    }
    return createTextureOfCopy(renderSystem, texturePath, compressed);
}

LightType lightTypeFromName(const std::string& name)
{
    const std::string lower = toLower(name);
    if (lower == "directional" || lower == "dir")
    {
        return LightType::Directional;
    }
    if (lower == "spot")
    {
        return LightType::Spot;
    }
    return LightType::Point;
}

ShadowType shadowTypeFromName(const std::string& name)
{
    return toLower(name) == "hard" ? ShadowType::Hard : ShadowType::Soft;
}

ShadowQuality shadowQualityFromName(const std::string& name)
{
    const std::string lower = toLower(name);
    if (lower == "low")
    {
        return ShadowQuality::Low;
    }
    if (lower == "medium" || lower == "mid")
    {
        return ShadowQuality::Medium;
    }
    return ShadowQuality::High;
}

bool nodeContainsCamera(const Node& node, const Camera* camera)
{
    for (const auto& object : node.objects())
    {
        if (object && object->asCamera() == camera)
        {
            return true;
        }
    }
    for (const auto& child : node.children())
    {
        if (child && nodeContainsCamera(*child, camera))
        {
            return true;
        }
    }
    return false;
}

void attachRenderable(
    Node& node,
    Mesh* mesh,
    const std::vector<Material*>& materials,
    Material* fallback,
    std::uint32_t layer)
{
    auto gameObject = std::make_unique<GameObject>();
    gameObject->setMesh(mesh);
    gameObject->setLayer(layer);

    const std::size_t slots = (!mesh || mesh->subMeshes().empty()) ? 1 : mesh->subMeshes().size();
    for (std::size_t i = 0; i < slots; ++i)
    {
        Material* material = nullptr;
        if (i < materials.size())
        {
            material = materials[i];
        }
        else if (!materials.empty())
        {
            material = materials.back();
        }
        else
        {
            material = fallback;
        }
        gameObject->addMaterial(material);
    }

    node.attach(std::move(gameObject));
}

std::filesystem::path sceneFilePath(const std::filesystem::path& sceneDir, const std::string& file)
{
    auto path = std::filesystem::path(file);
    if (path.is_relative())
    {
        path = sceneDir / path;
    }
    return path;
}

std::string imageCacheKey(const std::filesystem::path& path, ColorSpace space)
{
    return pathToUtf8(path) + (space == ColorSpace::sRGB ? "|srgb" : "|linear");
}

// Two files that hold the same picture have one texture. A compressed copy records the size
// and the hash of the file it was made from, so its header is enough to know. An image that
// has no copy to load goes by its path: reading it whole to compare costs what sharing saves.
const std::string& textureShareKey(
    RenderSystem& renderSystem,
    const std::filesystem::path& path,
    ColorSpace space,
    std::unordered_map<std::string, std::string>& known)
{
    const std::string file = imageCacheKey(path, space);
    const auto [found, fresh] = known.try_emplace(file, file);
    std::uint64_t bytes = 0;
    std::uint32_t hash = 0;
    if (fresh && renderSystem.supportsCompressedTextures() && compressedCopySource(path, space, bytes, hash))
    {
        found->second = "=" + std::to_string(bytes) + ":" + std::to_string(hash) + (space == ColorSpace::sRGB ? "|srgb" : "|linear");
    }
    return found->second;
}

// The pictures that were read and wait their turn to become textures stay under this many
// bytes, decoded images and compressed copies together: past it the threads that read stop
// until the thread that loads the scene catches up.
constexpr std::size_t kDecodedAheadBytes = std::size_t(256) << 20;

unsigned sceneLoadThreads(std::size_t jobs);

// The files of a scene that is being loaded, read on other threads ahead of the thread
// that makes their meshes and textures, in the order that thread asks for them.
struct SceneFilesAhead
{
    enum class Kind : std::uint8_t
    {
        Mesh,
        Image, // a picture's pixels
        Copy,  // a picture's compressed copy, which the GPU gets as it is
    };
    struct Job
    {
        Kind kind = Kind::Mesh;
        std::filesystem::path path; // of the mesh, or of the picture a material names
        ColorSpace space = ColorSpace::sRGB;
    };
    // What one file gave. Its part is empty when the file could not be read.
    struct Decoded
    {
        Kind kind = Kind::Mesh;
        std::unique_ptr<Asset> mesh;
        Image image;
        CompressedImage copy;
    };

    std::vector<Job> jobs;
    std::unordered_map<std::string, std::size_t> pictures; // the job of a picture, by imageCacheKey
    std::unique_ptr<DecodeAhead<Decoded>> ahead;

    // After the jobs are listed, and before the first of them is asked for.
    void start(std::size_t cap = kDecodedAheadBytes)
    {
        ahead = std::make_unique<DecodeAhead<Decoded>>(
            jobs.size(),
            sceneLoadThreads(jobs.size()),
            cap,
            [this](std::size_t job) {
                const Job& from = jobs[job];
                Decoded file;
                file.kind = from.kind;
                try
                {
                    if (from.kind == Kind::Mesh)
                    {
                        file.mesh = Asset::load(from.path);
                    }
                    else if (from.kind == Kind::Image)
                    {
                        if (!loadImage(from.path, file.image, from.space))
                        {
                            file.image = Image{};
                        }
                    }
                    else if (!loadCompressedImage(compressedTexturePath(from.path, from.space), file.copy))
                    {
                        file.copy = CompressedImage{};
                    }
                }
                catch (const std::exception& ex)
                {
                    logError("Scene load: %s (%s)", ex.what(), pathToUtf8(from.path).c_str());
                    file = Decoded{};
                    file.kind = from.kind;
                }
                return file;
            },
            // A mesh stays in the scene: it is not something that waits to be let go.
            [](const Decoded& file) { return file.image.pixels.size() + file.copy.data.size(); });
    }

    unsigned threads() const { return ahead ? ahead->workers() : 0; }

    std::unique_ptr<Asset> takeMesh(std::size_t job)
    {
        Decoded file;
        if (ahead)
        {
            ahead->take(job, file);
        }
        return std::move(file.mesh);
    }

    // What was read ahead of the picture with this key. False when nothing was: the caller
    // reads the file itself.
    bool takePicture(const std::string& key, Decoded& out)
    {
        const auto job = pictures.find(key);
        return ahead && job != pictures.end() && ahead->take(job->second, out);
    }
};

bool loadMeshAsset(
    const nlohmann::json& json,
    const std::filesystem::path& sceneDir,
    AssetCatalog& catalog,
    PendingScene& pending,
    std::unique_ptr<Asset>* preloaded = nullptr)
{
    const std::string id = json.value("id", "");
    if (idTaken(catalog, pending, id))
    {
        logError("Mesh asset needs a unique id");
        return false;
    }

    const std::string file = json.value("file", json.value("path", ""));
    if (file.empty())
    {
        logError("Mesh asset '%s' has no file", id.c_str());
        return false;
    }

    const auto path = sceneFilePath(sceneDir, file);

    std::unique_ptr<Asset> loaded = preloaded ? std::move(*preloaded) : Asset::load(path);
    if (!loaded || !loaded->mesh())
    {
        return false;
    }

    LoadedAsset record;
    record.id = id;
    record.type = "mesh";
    record.file = file;
    pending.meshIds.emplace(loaded->mesh(), id);
    pending.assets.push_back(std::move(record));
    catalog.meshes.emplace(id, loaded->mesh());
    pending.meshAssets.push_back(std::move(loaded));
    return true;
}

bool loadMaterialAsset(
    const nlohmann::json& json,
    const std::filesystem::path& sceneDir,
    RenderSystem& renderSystem,
    AssetCatalog& catalog,
    PendingScene& pending,
    SceneFilesAhead* ahead = nullptr)
{
    const std::string id = json.value("id", "");
    if (idTaken(catalog, pending, id))
    {
        logError("Material asset needs a unique id");
        return false;
    }

    auto material = std::make_unique<Material>();
    material->setName(json.value("name", id));
    material->setShader(json.value("shader", "gbuffer"));
    material->setMetallic(json.value("metallic", 0.f));
    material->setRoughness(json.value("roughness", 0.5f));
    {
        vector3 albedoColor{1.f, 1.f, 1.f};
        if (readVec3(json, "albedoColor", albedoColor) || readVec3(json, "color", albedoColor))
        {
            material->setAlbedoColor(albedoColor);
        }
        vector3 emissiveColor{0.f, 0.f, 0.f};
        if (readVec3(json, "emissive", emissiveColor))
        {
            material->setEmissiveColor(emissiveColor);
        }
        material->setEmissiveIntensity(json.value("emissiveIntensity", 0.f));
        if (json.contains("transparent") && json["transparent"].is_boolean())
        {
            material->setTransparent(json["transparent"].get<bool>());
        }
        if (json.contains("opacity") && json["opacity"].is_number())
        {
            material->setOpacity(json["opacity"].get<float>());
        }
        if (json.contains("cutout") && json["cutout"].is_boolean())
        {
            material->setCutout(json["cutout"].get<bool>());
        }
        if (json.contains("alphaCutoff") && json["alphaCutoff"].is_number())
        {
            material->setAlphaCutoff(json["alphaCutoff"].get<float>());
        }
        if (json.contains("doubleSided") && json["doubleSided"].is_boolean())
        {
            material->setDoubleSided(json["doubleSided"].get<bool>());
        }
        if (json.contains("faceShade") && json["faceShade"].is_number())
        {
            material->setFaceShade(json["faceShade"].get<float>());
        }
        if (json.contains("faceFlat") && json["faceFlat"].is_number())
        {
            material->setFaceFlat(json["faceFlat"].get<float>());
        }
        if (json.contains("lineWidth") && json["lineWidth"].is_number())
        {
            material->setLineWidth(json["lineWidth"].get<float>());
        }
    }

    LoadedAsset record;
    record.id = id;
    record.type = "material";
    record.shader = material->shader();
    record.name = material->name();

    if (json.contains("textures") && json["textures"].is_object())
    {
        for (auto it = json["textures"].begin(); it != json["textures"].end(); ++it)
        {
            const std::string slot = it.key();
            const std::string file = it.value().get<std::string>();
            record.textures.emplace_back(slot, file);
            const auto texturePath = sceneFilePath(sceneDir, file);
            const ColorSpace space = colorSpaceForSlot(slot, material->shader());
            const std::string& key = textureShareKey(renderSystem, texturePath, space, pending.shareKeys);
            if (pending.onDemand && pending.onDemand->waiting.count(id) != 0)
            {
                pending.onDemand->materials[material.get()].push_back({slot, key});
                SceneOnDemand::Picture& picture = pending.onDemand->pictures[key];
                picture.path = texturePath;
                picture.space = space;
                continue;
            }
            const auto shared = pending.sharedTextures.find(key);
            if (shared != pending.sharedTextures.end())
            {
                material->setSlotTexture(slot.c_str(), shared->second);
                continue;
            }

            // Read ahead by the scene's load, or here: a material read by itself.
            SceneFilesAhead::Decoded read;
            const bool readAhead = ahead && ahead->takePicture(imageCacheKey(texturePath, space), read);
            const bool pixelsAhead = readAhead && read.kind == SceneFilesAhead::Kind::Image;
            std::unique_ptr<Texture> texture;
            if (!readAhead)
            {
                texture = createCompressedMaterialTexture(renderSystem, texturePath, space);
            }
            else if (!read.copy.empty())
            {
                texture = createTextureOfCopy(renderSystem, texturePath, read.copy);
            }
            if (!texture)
            {
                Image image;
                const Image* pixels = nullptr;
                if (pixelsAhead)
                {
                    // Its file was tried once already: it is not read again.
                    pixels = read.image.empty() ? nullptr : &read.image;
                }
                else if (loadImage(texturePath, image, space))
                {
                    // No pixels were read ahead, or a compressed copy was and the GPU refused
                    // it, or the copy could not be read.
                    pixels = &image;
                }
                if (!pixels)
                {
                    logError(
                        "Material '%s' texture missing, skipped: %s",
                        id.c_str(),
                        pathToUtf8(texturePath).c_str());
                    continue;
                }
                texture = renderSystem.createTexture(*pixels);
            }
            if (!texture)
            {
                logError(
                    "Material '%s' could not create texture '%s'",
                    id.c_str(),
                    pathToUtf8(texturePath).c_str());
                continue;
            }
            material->setSlotTexture(slot.c_str(), texture.get());
            pending.sharedTextures.emplace(key, texture.get());
            pending.textures.push_back(std::move(texture));
        }
    }

    catalog.materials.emplace(id, material.get());
    pending.materialIds.emplace(material.get(), id);
    pending.assets.push_back(std::move(record));
    pending.materials.push_back(std::move(material));
    return true;
}

bool recordUnloadedAsset(const nlohmann::json& json, const AssetCatalog& catalog, PendingScene& pending)
{
    const std::string type = toLower(json.value("type", ""));
    if (type != "mesh" && type != "material")
    {
        logError("Unknown asset type '%s'", json.value("type", "").c_str());
        return false;
    }

    const std::string id = json.value("id", "");
    if (idTaken(catalog, pending, id))
    {
        logError("%s asset needs a unique id", type.c_str());
        return false;
    }

    LoadedAsset record;
    record.id = id;
    record.type = type;
    record.resident = false;
    record.source = json;
    if (type == "mesh")
    {
        record.file = json.value("file", json.value("path", ""));
        if (record.file.empty())
        {
            logError("Mesh asset '%s' has no file", id.c_str());
            return false;
        }
    }
    else
    {
        record.shader = json.value("shader", "gbuffer");
        record.name = json.value("name", id);
        if (json.contains("textures") && json["textures"].is_object())
        {
            for (auto it = json["textures"].begin(); it != json["textures"].end(); ++it)
            {
                if (it.value().is_string())
                {
                    record.textures.emplace_back(it.key(), it.value().get<std::string>());
                }
            }
        }
    }
    pending.assets.push_back(std::move(record));
    return true;
}

unsigned sceneLoadThreads(std::size_t jobs)
{
#if defined(__EMSCRIPTEN__)
    (void)jobs;
    return 1;
#else
    unsigned threads = hardwareThreadCount();
    if (jobs < threads)
    {
        threads = static_cast<unsigned>(jobs);
    }
    return threads;
#endif
}

template <typename Body>
void parallelJobs(std::size_t count, Body&& body)
{
    const unsigned threads = sceneLoadThreads(count);
    if (threads <= 1)
    {
        for (std::size_t index = 0; index < count; ++index)
        {
            body(index);
        }
        return;
    }

    std::atomic<std::size_t> next{0};
    std::vector<std::thread> pool;
    pool.reserve(threads);
    for (unsigned worker = 0; worker < threads; ++worker)
    {
        pool.emplace_back([&]() {
            for (;;)
            {
                const std::size_t index = next.fetch_add(1);
                if (index >= count)
                {
                    return;
                }
                try
                {
                    body(index);
                }
                catch (const std::exception& ex)
                {
                    logError("Scene load worker: %s", ex.what());
                }
            }
        });
    }
    for (std::thread& worker : pool)
    {
        worker.join();
    }
}

// Reads a scene's assets. The files of the ones read now are decoded on other threads, ahead
// of this one, which makes the meshes and the textures in the order of the list. With
// referencedOnly, the assets it does not name stay on disk; so do the ones that wait in a
// scene loaded on demand.
bool loadAssets(
    const nlohmann::json& assetsJson,
    const std::filesystem::path& sceneDir,
    RenderSystem& renderSystem,
    AssetCatalog& catalog,
    PendingScene& pending,
    const std::unordered_set<std::string>* referencedOnly)
{
    enum class Plan : std::uint8_t
    {
        Leave,    // not named by the scene: on disk
        Wait,     // a mesh of a scene on demand: on disk until it is brought
        Mesh,
        Material,
    };
    const std::size_t count = assetsJson.size();
    std::vector<Plan> plan(count, Plan::Leave);
    std::vector<std::size_t> meshJob(count, 0);
    SceneFilesAhead files;
    std::unordered_set<std::string> imageKeys;
    std::unordered_set<std::string> ids;

    std::size_t index = 0;
    for (const auto& assetJson : assetsJson)
    {
        const std::string type = toLower(assetJson.value("type", ""));
        const std::string id = assetJson.value("id", "");
        if (type != "mesh" && type != "material")
        {
            logError("Unknown asset type '%s'", assetJson.value("type", "").c_str());
            return false;
        }
        if (id.empty() || !ids.insert(id).second)
        {
            logError("%s asset needs a unique id", type.c_str());
            return false;
        }
        const std::string meshFile = type == "mesh" ? assetJson.value("file", assetJson.value("path", "")) : std::string();
        if (type == "mesh" && meshFile.empty())
        {
            logError("Mesh asset '%s' has no file", id.c_str());
            return false;
        }

        const bool waits = pending.onDemand && pending.onDemand->waiting.count(id) != 0;
        if (referencedOnly && referencedOnly->find(id) == referencedOnly->end())
        {
            plan[index] = Plan::Leave;
        }
        else if (type == "mesh")
        {
            if (waits)
            {
                plan[index] = Plan::Wait;
            }
            else
            {
                plan[index] = Plan::Mesh;
                meshJob[index] = files.jobs.size();
                files.jobs.push_back({SceneFilesAhead::Kind::Mesh, sceneFilePath(sceneDir, meshFile), ColorSpace::sRGB});
            }
        }
        else
        {
            plan[index] = Plan::Material;
            // A material that waits has its textures read when it is brought.
            if (!waits && assetJson.contains("textures") && assetJson["textures"].is_object())
            {
                const std::string shader = assetJson.value("shader", "gbuffer");
                for (auto it = assetJson["textures"].begin(); it != assetJson["textures"].end(); ++it)
                {
                    if (!it.value().is_string())
                    {
                        continue;
                    }
                    const auto path = sceneFilePath(sceneDir, it.value().get<std::string>());
                    const ColorSpace space = colorSpaceForSlot(it.key(), shader);
                    const std::string key = imageCacheKey(path, space);
                    // Once for each picture: its compressed copy when that is what the GPU
                    // gets, its pixels when not.
                    if (!imageKeys.insert(key).second)
                    {
                        continue;
                    }
                    const bool copy = compressedTextureReady(renderSystem, path, space);
                    files.pictures.emplace(key, files.jobs.size());
                    files.jobs.push_back({copy ? SceneFilesAhead::Kind::Copy : SceneFilesAhead::Kind::Image, path, space});
                }
            }
        }
        ++index;
    }

    files.start();

    std::size_t readCount = 0;
    std::size_t kept = 0;
    index = 0;
    for (const auto& assetJson : assetsJson)
    {
        switch (plan[index])
        {
        case Plan::Leave:
            if (!recordUnloadedAsset(assetJson, catalog, pending))
            {
                return false;
            }
            ++kept;
            break;
        case Plan::Wait:
            if (!recordUnloadedAsset(assetJson, catalog, pending))
            {
                return false;
            }
            pending.onDemand->meshes[pending.assets.back().id].path = sceneFilePath(sceneDir, pending.assets.back().file);
            break;
        case Plan::Mesh:
        {
            std::unique_ptr<Asset> decoded = files.takeMesh(meshJob[index]);
            if (!loadMeshAsset(assetJson, sceneDir, catalog, pending, &decoded))
            {
                return false;
            }
            ++readCount;
            break;
        }
        case Plan::Material:
            if (!loadMaterialAsset(assetJson, sceneDir, renderSystem, catalog, pending, &files))
            {
                return false;
            }
            ++readCount;
            break;
        }
        ++index;
    }

    if (files.threads() > 1)
    {
        logInfo(
            "Scene load read %zu files on %u threads (%zu MB of pictures waited at most)",
            files.jobs.size(),
            files.threads(),
            (files.ahead->peak() + (std::size_t(1) << 19)) >> 20);
    }
    if (referencedOnly && kept > 0)
    {
        logInfo("Scene load read %zu assets and left %zu on disk", readCount, kept);
    }
    return true;
}

bool resolveMaterials(
    const nlohmann::json& json,
    const AssetCatalog& catalog,
    std::vector<Material*>& out)
{
    std::vector<std::string> ids;
    if (json.contains("materials") && json["materials"].is_array())
    {
        for (const auto& entry : json["materials"])
        {
            ids.push_back(entry.get<std::string>());
        }
    }
    else if (json.contains("material") && json["material"].is_string())
    {
        ids.push_back(json["material"].get<std::string>());
    }

    for (const auto& id : ids)
    {
        auto it = catalog.materials.find(id);
        if (it == catalog.materials.end())
        {
            logError("Unknown material '%s'", id.c_str());
            return false;
        }
        out.push_back(it->second);
    }
    return true;
}

// Each kind of node object is read by a function of its own, kept out of line. Read in one
// function they made the largest function of the web player by far (over 600 KB of
// WebAssembly with 30 000 locals), which a browser's optimizing compiler ran out of memory on.
#if defined(_MSC_VER)
#define MH_SCENE_NOINLINE __declspec(noinline)
#else
#define MH_SCENE_NOINLINE __attribute__((noinline))
#endif

MH_SCENE_NOINLINE bool loadMeshObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    const std::string id = json.value("id", "");
    auto it = catalog.meshes.find(id);
    const bool waits = it == catalog.meshes.end() && catalog.onDemand && catalog.onDemand->meshes.count(id) != 0;
    if (it == catalog.meshes.end() && !waits)
    {
        logError("Unknown mesh '%s'", id.c_str());
        return false;
    }

    std::vector<Material*> materials;
    if (!resolveMaterials(json, catalog, materials))
    {
        return false;
    }
    attachRenderable(
        node,
        waits ? nullptr : it->second,
        materials,
        untexturedMaterial,
        json.value("layer", kLayerDefault));
    if (GameObject* mesh = node.objects().empty() ? nullptr : node.objects().back()->asGameObject())
    {
        const bool texturesWait = catalog.onDemand && std::any_of(materials.begin(), materials.end(), [&](const Material* one) {
            return catalog.onDemand->materials.count(one) != 0;
        });
        if (waits || texturesWait)
        {
            // Without the mesh there is one material: the others are the ones the file names.
            for (std::size_t slot = mesh->materials().size(); waits && slot < materials.size(); ++slot)
            {
                mesh->addMaterial(materials[slot]);
            }
            catalog.onDemand->objects[mesh].mesh = waits ? id : std::string{};
            mesh->setOnDemandRecord(catalog.onDemand);
        }
        if (json.contains("dissolve"))
        {
            mesh->setDissolve(json.value("dissolve", 0.f));
        }
        const std::string styleName = toLower(json.value("dissolveStyle", "points"));
        if (styleName == "edge")
        {
            mesh->setDissolveStyle(DissolveStyle::Edge);
        }
        else if (styleName == "chunks")
        {
            mesh->setDissolveStyle(DissolveStyle::Chunks);
        }
        else if (styleName == "sweep")
        {
            mesh->setDissolveStyle(DissolveStyle::Sweep);
        }
        else if (styleName == "noise")
        {
            mesh->setDissolveStyle(DissolveStyle::Noise);
        }
        vector3 edgeColor;
        if (readVec3(json, "dissolveEdge", edgeColor))
        {
            mesh->setDissolveEdgeColor(edgeColor);
        }
        if (json.contains("highlight"))
        {
            mesh->setHighlight(json.value("highlight", 0.f));
        }
        vector3 highlightColor;
        if (readVec3(json, "highlightColor", highlightColor))
        {
            mesh->setHighlightColor(highlightColor);
        }
        if (json.contains("outline") && json["outline"].is_boolean())
        {
            mesh->setOutline(json["outline"].get<bool>());
        }
        vector3 outlineColor;
        if (readVec3(json, "outlineColor", outlineColor))
        {
            mesh->setOutlineColor(outlineColor);
        }
        if (json.contains("water") && json["water"].is_boolean())
        {
            mesh->setWater(json["water"].get<bool>());
        }
        vector3 waterColor;
        if (readVec3(json, "waterColor", waterColor))
        {
            mesh->setWaterColor(waterColor);
        }
        if (json.contains("fresnel") && json["fresnel"].is_boolean())
        {
            mesh->setFresnel(json["fresnel"].get<bool>());
        }
        vector3 fresnelColor;
        if (readVec3(json, "fresnelColor", fresnelColor))
        {
            mesh->setFresnelColor(fresnelColor);
        }
        if (json.contains("fresnelIntensity") && json["fresnelIntensity"].is_number())
        {
            mesh->setFresnelIntensity(json["fresnelIntensity"].get<float>());
        }
        if (json.contains("decal") && json["decal"].is_boolean())
        {
            mesh->setDecal(json["decal"].get<bool>());
        }
        if (json.contains("ghost") && json["ghost"].is_number())
        {
            mesh->setGhost(json["ghost"].get<float>());
        }
        vector3 ghostColor;
        if (readVec3(json, "ghostColor", ghostColor))
        {
            mesh->setGhostColor(ghostColor);
        }
    }
    return true;
}

MH_SCENE_NOINLINE bool loadLightObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    vector3 value;
    auto light = std::make_unique<Light>();
    light->setType(lightTypeFromName(json.value("lightType", "point")));
    if (readVec3(json, "color", value))
    {
        light->setColor(value);
    }
    light->setIntensity(json.value("intensity", light->intensity()));
    light->setRange(json.value("range", light->range()));
    light->setInnerCone(json.value("innerCone", light->innerCone()));
    light->setOuterCone(json.value("outerCone", light->outerCone()));
    light->setCastShadows(json.value("castShadows", true));
    light->setShadowType(shadowTypeFromName(json.value("shadowType", "soft")));
    light->setShadowStrength(json.value("shadowStrength", 1.f));
    light->setShadowQuality(shadowQualityFromName(json.value("shadowQuality", "high")));
    light->setAngularDiameter(json.value("angularDiameter", light->angularDiameter()));
    if (json.contains("shafts") && json["shafts"].is_number())
    {
        light->setShafts(json["shafts"].get<float>());
    }
    node.attach(std::move(light));
    return true;
}

MH_SCENE_NOINLINE bool loadCameraObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)catalog;
    (void)untexturedMaterial;
    auto camera = std::make_unique<Camera>();
    camera->setPerspective(
        json.value("fov", 60.f),
        aspect,
        json.value("near", 0.1f),
        json.value("far", 100.f));
    const std::string projection = json.value("projection", "perspective");
    camera->setOrthographic(projection == "orthographic" || projection == "ortho");
    if (json.contains("orthoSize") && json["orthoSize"].is_number())
    {
        camera->setOrthoSize(json["orthoSize"].get<float>());
    }
    if (json.contains("pixelsPerUnit") && json["pixelsPerUnit"].is_number())
    {
        camera->setPixelsPerUnit(json["pixelsPerUnit"].get<float>());
    }
    if (json.contains("integerZoom") && json["integerZoom"].is_number())
    {
        camera->setIntegerZoom(static_cast<int>(json["integerZoom"].get<double>()));
    }
    camera->setDrawToFarPlane(json.contains("drawToFarPlane") && json["drawToFarPlane"].is_boolean() && json["drawToFarPlane"].get<bool>());
    camera->setEnabled(json.value("enabled", true));
    camera->setPriority(json.value("priority", 0));
    camera->setCullingMask(json.value("cullingMask", kLayerAll));
    vector3 background;
    if (readVec3(json, "background", background))
    {
        camera->setBackground(background);
    }
    camera->postProcess().setEnabled(json.value("postProcessEnabled", true));
    if (json.contains("postProcess") && json["postProcess"].is_array())
    {
        for (const auto& entry : json["postProcess"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            PostProcessPass pass;
            pass.name = entry.value("name", "");
            pass.enabled = entry.value("enabled", true);
            pass.mode = entry.value("mode", "");
            if (!pass.name.empty())
            {
                if (pass.name == "bloom")
                {
                    BloomSettings bloom;
                    bloom.strength = entry.value("strength", bloom.strength);
                    bloom.threshold = entry.value("threshold", bloom.threshold);
                    bloom.knee = entry.value("knee", bloom.knee);
                    bloom.clamp = entry.value("clamp", bloom.clamp);
                    camera->setBloomSettings(bloom);
                }
                else if (pass.name == "depthOfField")
                {
                    DepthOfFieldSettings focus;
                    focus.focusDistance = entry.value("focusDistance", focus.focusDistance);
                    focus.focusRange = entry.value("focusRange", focus.focusRange);
                    focus.blurRange = entry.value("blurRange", focus.blurRange);
                    focus.maxBlur = entry.value("maxBlur", focus.maxBlur);
                    focus.nearBlurRange = entry.value("nearBlurRange", focus.nearBlurRange);
                    camera->setDepthOfField(focus);
                    camera->setFocusNode(entry.value("focusNode", std::string{}));
                }
                else if (pass.name == "vignette")
                {
                    VignetteSettings vignette;
                    vignette.strength = entry.value("strength", vignette.strength);
                    camera->setVignette(vignette);
                }
                camera->postProcess().passes().push_back(std::move(pass));
            }
        }
    }
    node.attach(std::move(camera));
    return true;
}

MH_SCENE_NOINLINE bool loadParticlesObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto emitter = std::make_unique<ParticleEmitter>();
    // Stopped while it is read, and started by "playing" once the bursts and the start
    // delay are in: an emitter is made playing, and a burst set on a playing emitter
    // counts as fired when its time has come, so a burst at 0 would never fire and the
    // start delay would not be waited.
    emitter->setPlaying(false);
    emitter->setRate(json.value("rate", emitter->rate()));
    vector3 value;
    if (readVec3(json, "velocity", value))
    {
        emitter->setVelocity(value);
    }
    // Min–max authoring. A single key → min = max = that value.
    if (json.contains("lifetimeMin") || json.contains("lifetimeMax"))
    {
        const float legacy = json.value("lifetime", emitter->lifetimeMax());
        emitter->setLifetimeMin(json.value("lifetimeMin", legacy));
        emitter->setLifetimeMax(json.value("lifetimeMax", legacy));
    }
    else if (json.contains("lifetime"))
    {
        emitter->setLifetime(json.value("lifetime", emitter->lifetime()));
    }
    if (json.contains("sizeMin") || json.contains("sizeMax"))
    {
        const float legacy = json.value("size", emitter->sizeMax());
        emitter->setSizeMin(json.value("sizeMin", legacy));
        emitter->setSizeMax(json.value("sizeMax", legacy));
    }
    else if (json.contains("size"))
    {
        emitter->setSize(json.value("size", emitter->size()));
    }
    if (json.contains("rotationMin") || json.contains("rotationMax"))
    {
        emitter->setRotationMin(json.value("rotationMin", emitter->rotationMin()));
        emitter->setRotationMax(json.value("rotationMax", emitter->rotationMax()));
    }
    if (json.contains("speedMin") || json.contains("speedMax"))
    {
        const float fromVel = emitter->velocity().length();
        emitter->setSpeedMin(json.value("speedMin", fromVel));
        emitter->setSpeedMax(json.value("speedMax", fromVel));
    }
    else
    {
        // No speed range authored: use |velocity| so old scenes keep speed.
        const float fromVel = emitter->velocity().length();
        emitter->setSpeedMin(fromVel);
        emitter->setSpeedMax(fromVel);
    }
    emitter->setSpread(json.value("spread", emitter->spread()));
    if (readVec3(json, "color", value))
    {
        emitter->setColor(value);
    }
    emitter->setAlphaStart(json.value("alphaStart", 1.f));
    auto loadFloatOverLifetime = [](const nlohmann::json& root, const char* key,
                                       FloatOverLifetimeModule fallback) -> FloatOverLifetimeModule {
        FloatOverLifetimeModule module = std::move(fallback);
        if (!root.contains(key) || !root[key].is_object())
        {
            return module;
        }
        const nlohmann::json& blob = root[key];
        module.enabled = blob.value("enabled", module.enabled);
        if (blob.contains("mode") && blob["mode"].is_string())
        {
            CurveMode mode = module.curve.mode;
            if (curveModeFromName(blob["mode"].get<std::string>(), mode))
            {
                module.curve.mode = mode;
            }
        }
        module.curve.constant = blob.value("constant", module.curve.constant);
        module.curve.constantMax = blob.value("constantMax", module.curve.constant);
        const auto loadKeys = [&blob](const char* name, AnimCurve& curve) {
            if (!blob.contains(name) || !blob[name].is_array())
            {
                return;
            }
            curve.keys.clear();
            for (const auto& entry : blob[name])
            {
                if (!entry.is_object())
                {
                    continue;
                }
                AnimCurve::Key keyframe;
                keyframe.t = entry.value("t", 0.f);
                keyframe.v = entry.value("v", 1.f);
                if (entry.contains("interp") && entry["interp"].is_string())
                {
                    curveInterpFromName(entry["interp"].get<std::string>(), keyframe.interp);
                }
                if (entry.contains("in") && entry["in"].is_number() && entry.contains("out") &&
                    entry["out"].is_number())
                {
                    keyframe.inTangent = entry["in"].get<float>();
                    keyframe.outTangent = entry["out"].get<float>();
                    keyframe.autoTangent = false;
                }
                curve.keys.push_back(keyframe);
            }
            curve.sortKeys();
        };
        loadKeys("keys", module.curve.curve);
        loadKeys("keysMax", module.curve.curveMax);
        return module;
    };
    auto loadColorOverLifetime = [](const nlohmann::json& root, const char* key,
                                       ColorOverLifetimeModule fallback) -> ColorOverLifetimeModule {
        ColorOverLifetimeModule module = std::move(fallback);
        if (!root.contains(key) || !root[key].is_object())
        {
            return module;
        }
        const nlohmann::json& blob = root[key];
        module.enabled = blob.value("enabled", module.enabled);
        if (blob.contains("keys") && blob["keys"].is_array())
        {
            module.gradient.keys.clear();
            for (const auto& entry : blob["keys"])
            {
                if (!entry.is_object())
                {
                    continue;
                }
                ColorGradient::Key keyframe;
                keyframe.t = entry.value("t", 0.f);
                if (entry.contains("rgb") && entry["rgb"].is_array() && entry["rgb"].size() >= 3)
                {
                    keyframe.rgb = {
                        entry["rgb"][0].get<float>(),
                        entry["rgb"][1].get<float>(),
                        entry["rgb"][2].get<float>()};
                }
                else
                {
                    keyframe.rgb = {
                        entry.value("r", 1.f),
                        entry.value("g", 1.f),
                        entry.value("b", 1.f)};
                }
                keyframe.a = entry.value("a", 1.f);
                module.gradient.keys.push_back(keyframe);
            }
            module.gradient.sortKeys();
        }
        return module;
    };
    emitter->setColorRandom(json.value("colorRandom", false));
    emitter->setAlphaRandom(json.value("alphaRandom", false));
    emitter->setImmortal(json.value("immortal", false));
    if (json.contains("uvRect") && json["uvRect"].is_array() && json["uvRect"].size() >= 4)
    {
        emitter->setUvRect(
            json["uvRect"][0].get<float>(), json["uvRect"][1].get<float>(), json["uvRect"][2].get<float>(),
            json["uvRect"][3].get<float>());
    }
    if (json.contains("corners") && json["corners"].is_object())
    {
        const nlohmann::json& blob = json["corners"];
        ParticleEmitter::CardCorners corners;
        corners.enabled = blob.value("enabled", true);
        for (std::size_t c = 0; c < 4; ++c)
        {
            if (blob.contains("positions") && blob["positions"].is_array() && blob["positions"].size() > c &&
                blob["positions"][c].is_array() && blob["positions"][c].size() >= 2)
            {
                corners.position[c][0] = blob["positions"][c][0].get<float>();
                corners.position[c][1] = blob["positions"][c][1].get<float>();
            }
            if (blob.contains("colors") && blob["colors"].is_array() && blob["colors"].size() > c &&
                blob["colors"][c].is_array() && blob["colors"][c].size() >= 4)
            {
                for (std::size_t channel = 0; channel < 4; ++channel)
                {
                    corners.color[c][channel] = blob["colors"][c][channel].get<float>();
                }
            }
        }
        emitter->setCorners(corners);
    }
    if (json.contains("pivot") && json["pivot"].is_array() && json["pivot"].size() >= 2)
    {
        emitter->setPivot(json["pivot"][0].get<float>(), json["pivot"][1].get<float>());
    }
    emitter->setArcSteps(json.value("arcSteps", emitter->arcSteps()));
    emitter->setAlphaMax(json.value("alphaMax", 1.f));
    if (readVec3(json, "colorMax", value))
    {
        emitter->setColorMax(value);
    }
    emitter->setSimulationSpeed(json.value("simulationSpeed", 1.f));
    emitter->setLineLength(json.value("lineLength", emitter->lineLength()));
    emitter->setStartDelay(json.value("startDelay", 0.f));
    if (json.contains("velocityRange") && json["velocityRange"].is_object())
    {
        vector3 low{};
        vector3 high{};
        readVec3(json["velocityRange"], "min", low);
        readVec3(json["velocityRange"], "max", high);
        emitter->setVelocityRange(low, high);
    }
    if (json.contains("accelerationRange") && json["accelerationRange"].is_object())
    {
        vector3 low{};
        vector3 high{};
        readVec3(json["accelerationRange"], "min", low);
        readVec3(json["accelerationRange"], "max", high);
        emitter->setAccelerationRange(low, high);
    }
    // A curve of the two modules below: metres or degrees, nothing where it is not saved.
    const auto loadAxisCurve = [&](const nlohmann::json& blob, const char* key, FloatCurve& curve) {
        FloatOverLifetimeModule module;
        module.curve = curve;
        curve = loadFloatOverLifetime(blob, key, module).curve;
    };
    if (json.contains("positionOverLifetime") && json["positionOverLifetime"].is_object())
    {
        const nlohmann::json& blob = json["positionOverLifetime"];
        ParticleEmitter::PositionOverLifetime path;
        path.enabled = blob.value("enabled", true);
        loadAxisCurve(blob, "x", path.x);
        loadAxisCurve(blob, "y", path.y);
        loadAxisCurve(blob, "z", path.z);
        emitter->setPositionOverLifetime(path);
    }
    if (json.contains("rotation3D") && json["rotation3D"].is_object())
    {
        const nlohmann::json& blob = json["rotation3D"];
        ParticleEmitter::Rotation3D turn;
        turn.enabled = blob.value("enabled", true);
        readVec3(blob, "startMin", turn.startMin);
        turn.startMax = turn.startMin;
        readVec3(blob, "startMax", turn.startMax);
        readVec3(blob, "velocityMin", turn.velocityMin);
        turn.velocityMax = turn.velocityMin;
        readVec3(blob, "velocityMax", turn.velocityMax);
        readVec3(blob, "accelerationMin", turn.accelerationMin);
        turn.accelerationMax = turn.accelerationMin;
        readVec3(blob, "accelerationMax", turn.accelerationMax);
        turn.curves = blob.value("curves", false);
        loadAxisCurve(blob, "x", turn.x);
        loadAxisCurve(blob, "y", turn.y);
        loadAxisCurve(blob, "z", turn.z);
        turn.aboutAxis = blob.value("aboutAxis", false);
        readVec3(blob, "axisMin", turn.axisMin);
        turn.axisMax = turn.axisMin;
        readVec3(blob, "axisMax", turn.axisMax);
        emitter->setRotation3D(turn);
    }
    emitter->setFlipU(json.value("flipU", 0.f));
    emitter->setFrameBlend(json.value("frameBlend", false));
    emitter->setEmission(json.value("emission", 1.f));
    emitter->setSoftDistance(json.value("softDistance", 0.f));
    if (json.contains("cameraFade") && json["cameraFade"].is_array() && json["cameraFade"].size() >= 2)
    {
        emitter->setCameraFade(json["cameraFade"][0].get<float>(), json["cameraFade"][1].get<float>());
    }
    if (json.contains("uvScroll") && json["uvScroll"].is_array() && json["uvScroll"].size() >= 2)
    {
        emitter->setUvScroll(json["uvScroll"][0].get<float>(), json["uvScroll"][1].get<float>());
    }
    if (json.contains("parentParticles") && json["parentParticles"].is_object())
    {
        const nlohmann::json& blob = json["parentParticles"];
        ParticleEmitter::ParentParticles link;
        link.enabled = blob.value("enabled", true);
        ParticleEmitter::inheritFromName(blob.value("position", std::string("always")), link.position);
        ParticleEmitter::inheritFromName(blob.value("rotation", std::string("never")), link.rotation);
        ParticleEmitter::inheritFromName(blob.value("scale", std::string("never")), link.scale);
        ParticleEmitter::inheritFromName(blob.value("color", std::string("never")), link.color);
        link.inheritVelocity = blob.value("inheritVelocity", 0.f);
        link.dieWithParent = blob.value("dieWithParent", false);
        ParticleEmitter::feedFromName(blob.value("emitOn", std::string("life")), link.emitOn);
        emitter->setParentParticles(link);
    }
    if (json.contains("ring") && json["ring"].is_object())
    {
        const nlohmann::json& blob = json["ring"];
        ParticleEmitter::RingSettings ring;
        FloatOverLifetimeModule shape;
        shape.curve = ring.inner;
        shape = loadFloatOverLifetime(json, "ring", shape);
        ring.enabled = shape.enabled;
        ring.inner = shape.curve;
        ring.segments = blob.value("segments", ring.segments);
        ring.arc = blob.value("arc", ring.arc);
        ring.middle = blob.value("middle", ring.middle);
        ring.innerHeight = blob.value("innerHeight", ring.innerHeight);
        ring.outerHeight = blob.value("outerHeight", ring.outerHeight);
        ring.uvRepeat = blob.value("uvRepeat", ring.uvRepeat);
        ParticleEmitter::ringUvFromName(blob.value("uv", std::string("across")), ring.uv);
        const auto readColor = [&](const char* key, float* out) {
            if (blob.contains(key) && blob[key].is_array() && blob[key].size() >= 4)
            {
                for (int channel = 0; channel < 4; ++channel)
                {
                    out[channel] = blob[key][static_cast<std::size_t>(channel)].get<float>();
                }
            }
        };
        readColor("innerColor", ring.innerColor);
        readColor("middleColor", ring.middleColor);
        readColor("outerColor", ring.outerColor);
        ParticleEmitter::ringColorsFromName(blob.value("colorMode", std::string("fixed")), ring.colorMode);
        readColor("innerColorEnd", ring.innerColorEnd);
        readColor("middleColorEnd", ring.middleColorEnd);
        readColor("outerColorEnd", ring.outerColorEnd);
        emitter->setRing(std::move(ring));
    }
    if (json.contains("secondTexture") && json["secondTexture"].is_object())
    {
        const nlohmann::json& blob = json["secondTexture"];
        ParticleEmitter::SecondTexture second;
        second.file = blob.value("file", std::string());
        ParticleEmitter::secondTextureModeFromName(blob.value("mode", std::string("mask")), second.mode);
        second.strength = blob.value("strength", second.strength);
        if (blob.contains("scale") && blob["scale"].is_array() && blob["scale"].size() >= 2)
        {
            second.scaleU = blob["scale"][0].get<float>();
            second.scaleV = blob["scale"][1].get<float>();
        }
        if (blob.contains("scroll") && blob["scroll"].is_array() && blob["scroll"].size() >= 2)
        {
            second.scrollU = blob["scroll"][0].get<float>();
            second.scrollV = blob["scroll"][1].get<float>();
        }
        emitter->setSecondTexture(std::move(second));
    }
    if (json.contains("cutoff") && json["cutoff"].is_object())
    {
        const nlohmann::json& blob = json["cutoff"];
        ParticleEmitter::CutoffSettings cutoff = emitter->cutoff();
        FloatOverLifetimeModule shape;
        shape.curve = cutoff.threshold;
        shape = loadFloatOverLifetime(json, "cutoff", shape);
        cutoff.enabled = shape.enabled;
        cutoff.threshold = shape.curve;
        cutoff.edgeWidth = blob.value("edgeWidth", cutoff.edgeWidth);
        cutoff.edgeIntensity = blob.value("edgeIntensity", cutoff.edgeIntensity);
        readVec3(blob, "edgeColor", cutoff.edgeColor);
        emitter->setCutoff(cutoff);
    }
    if (json.contains("killRule") && json["killRule"].is_object())
    {
        const nlohmann::json& blob = json["killRule"];
        ParticleEmitter::KillRule rule;
        if (blob.contains("shape") && blob["shape"].is_string())
        {
            ParticleEmitter::killShapeFromName(blob["shape"].get<std::string>(), rule.shape);
        }
        readVec3(blob, "center", rule.center);
        readVec3(blob, "size", rule.size);
        readVec3(blob, "normal", rule.normal);
        rule.killInside = blob.value("killInside", false);
        rule.worldSpace = blob.value("worldSpace", false);
        emitter->setKillRule(rule);
    }
    if (json.contains("forces") && json["forces"].is_array())
    {
        std::vector<ParticleEmitter::ForceField> forces;
        for (const auto& entry : json["forces"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            ParticleEmitter::ForceField field;
            field.enabled = entry.value("enabled", true);
            if (entry.contains("type") && entry["type"].is_string())
            {
                particleForceTypeFromName(entry["type"].get<std::string>(), field.type);
            }
            field.strength = entry.value("strength", field.strength);
            readVec3(entry, "position", field.position);
            readVec3(entry, "axis", field.axis);
            field.worldSpace = entry.value("worldSpace", false);
            if (entry.contains("falloff") && entry["falloff"].is_string())
            {
                particleForceFalloffFromName(entry["falloff"].get<std::string>(), field.falloff);
            }
            field.radius = entry.value("radius", field.radius);
            field.minRadius = entry.value("minRadius", field.minRadius);
            field.power = entry.value("power", field.power);
            field.coneAngle = entry.value("coneAngle", field.coneAngle);
            field.frequency = entry.value("frequency", field.frequency);
            field.scrollSpeed = entry.value("scrollSpeed", field.scrollSpeed);
            field.overLifetime = loadFloatOverLifetime(entry, "overLifetime", field.overLifetime);
            forces.push_back(std::move(field));
        }
        emitter->setForces(std::move(forces));
    }
    if (json.contains("lod") && json["lod"].is_object())
    {
        const nlohmann::json& blob = json["lod"];
        ParticleEmitter::LodSettings lod;
        lod.enabled = blob.value("enabled", false);
        if (blob.contains("levels") && blob["levels"].is_array())
        {
            for (const auto& entry : blob["levels"])
            {
                if (!entry.is_object())
                {
                    continue;
                }
                ParticleEmitter::LodLevel level;
                level.distance = entry.value("distance", level.distance);
                level.rateScale = entry.value("rateScale", level.rateScale);
                level.hidden = entry.value("hidden", false);
                level.emitWhileHidden = entry.value("emitWhileHidden", false);
                lod.levels.push_back(level);
            }
        }
        emitter->setLod(std::move(lod));
    }
    emitter->setSizeOverLifetime(
        loadFloatOverLifetime(json, "sizeOverLifetime", emitter->sizeOverLifetime()));
    emitter->setSizeSeparateAxes(json.value("sizeSeparateAxes", false));
    emitter->setSizeOverLifetimeY(
        loadFloatOverLifetime(json, "sizeOverLifetimeY", emitter->sizeOverLifetime()));
    emitter->setSizeOverLifetimeZ(
        loadFloatOverLifetime(json, "sizeOverLifetimeZ", emitter->sizeOverLifetime()));
    emitter->setSize3D(json.value("size3D", false));
    if (readVec3(json, "size3DMin", value))
    {
        emitter->setSize3DMin(value);
    }
    if (readVec3(json, "size3DMax", value))
    {
        emitter->setSize3DMax(value);
    }
    if (json.contains("limitVelocity") && json["limitVelocity"].is_object())
    {
        ParticleEmitter::LimitVelocitySettings limit = emitter->limitVelocity();
        FloatOverLifetimeModule shape;
        shape.enabled = limit.enabled;
        shape.curve = limit.limit;
        shape = loadFloatOverLifetime(json, "limitVelocity", shape);
        limit.enabled = shape.enabled;
        limit.limit = shape.curve;
        const nlohmann::json& blob = json["limitVelocity"];
        limit.dampen = blob.value("dampen", limit.dampen);
        limit.drag = blob.value("drag", limit.drag);
        emitter->setLimitVelocity(limit);
    }
    emitter->setFrameOverTime(
        loadFloatOverLifetime(json, "frameOverTime", emitter->frameOverTime()));
    emitter->setSheetCycles(json.value("sheetCycles", 1.f));
    {
        ColorOverLifetimeModule module = loadColorOverLifetime(json, "colorOverLifetime", emitter->colorOverLifetime());
        if (json.contains("colorOverLifetime") && json["colorOverLifetime"].is_object() &&
            json["colorOverLifetime"].contains("keysMax"))
        {
            // The other gradient of the random mode, read as the first one is.
            const nlohmann::json& blob = json["colorOverLifetime"];
            nlohmann::json other = nlohmann::json::object();
            other["max"] = {{"keys", blob["keysMax"]}};
            module.gradientMax = loadColorOverLifetime(other, "max", ColorOverLifetimeModule{}).gradient;
            module.random = blob.value("random", true);
        }
        emitter->setColorOverLifetime(module);
    }
    emitter->setAlphaOverLifetime(
        loadFloatOverLifetime(json, "alphaOverLifetime", emitter->alphaOverLifetime()));
    emitter->setVelocityOverLifetime(
        loadFloatOverLifetime(json, "velocityOverLifetime", emitter->velocityOverLifetime()));
    emitter->setRotationOverLifetime(
        loadFloatOverLifetime(json, "rotationOverLifetime", emitter->rotationOverLifetime()));
    if (json.contains("noise") && json["noise"].is_object())
    {
        const nlohmann::json& blob = json["noise"];
        ParticleEmitter::NoiseSettings noise = emitter->noise();
        noise.enabled = blob.value("enabled", noise.enabled);
        if (blob.contains("strength") && blob["strength"].is_number())
        {
            noise.strength = blob["strength"].get<float>();
        }
        if (blob.contains("frequency") && blob["frequency"].is_number())
        {
            noise.frequency = blob["frequency"].get<float>();
        }
        if (blob.contains("scrollSpeed") && blob["scrollSpeed"].is_number())
        {
            noise.scrollSpeed = blob["scrollSpeed"].get<float>();
        }
        if (blob.contains("octaves") && blob["octaves"].is_number())
        {
            noise.octaves = blob["octaves"].get<int>();
        }
        noise.damping = blob.value("damping", noise.damping);
        if (blob.contains("positionAmount") && blob["positionAmount"].is_number())
        {
            noise.positionAmount = blob["positionAmount"].get<float>();
        }
        if (blob.contains("rotationAmount") && blob["rotationAmount"].is_number())
        {
            noise.rotationAmount = blob["rotationAmount"].get<float>();
        }
        if (blob.contains("sizeAmount") && blob["sizeAmount"].is_number())
        {
            noise.sizeAmount = blob["sizeAmount"].get<float>();
        }
        if (blob.contains("quality") && blob["quality"].is_string())
        {
            ParticleNoiseQuality quality = noise.quality;
            if (particleNoiseQualityFromName(blob["quality"].get<std::string>(), quality))
            {
                noise.quality = quality;
            }
        }
        emitter->setNoise(noise);
    }
    if (json.contains("ribbon") && json["ribbon"].is_object())
    {
        const nlohmann::json& blob = json["ribbon"];
        ParticleEmitter::RibbonSettings ribbon;
        ribbon.enabled = blob.value("enabled", ribbon.enabled);
        ribbon.width = blob.value("width", ribbon.width);
        ribbon.sizeAffectsWidth = blob.value("sizeAffectsWidth", ribbon.sizeAffectsWidth);
        ribbon.widthHead = blob.value("widthHead", ribbon.widthHead);
        ribbon.widthMiddle = blob.value("widthMiddle", ribbon.widthMiddle);
        ribbon.widthTail = blob.value("widthTail", ribbon.widthTail);
        ParticleEmitter::ribbonUvFromName(blob.value("uv", std::string("stretch")), ribbon.uv);
        ribbon.tileLength = blob.value("tileLength", ribbon.tileLength);
        ribbon.smooth = blob.value("smooth", ribbon.smooth);
        ribbon.breakDistance = blob.value("breakDistance", ribbon.breakDistance);
        if (blob.contains("colors") && blob["colors"].is_object())
        {
            const nlohmann::json& tints = blob["colors"];
            ribbon.colors = tints.value("enabled", true);
            const auto tint = [&](const char* key, float* out) {
                if (tints.contains(key) && tints[key].is_array() && tints[key].size() >= 4)
                {
                    for (int i = 0; i < 4; ++i)
                    {
                        out[i] = tints[key][static_cast<std::size_t>(i)].get<float>();
                    }
                }
            };
            tint("left", ribbon.leftColor);
            tint("center", ribbon.centerColor);
            tint("right", ribbon.rightColor);
            tint("leftMiddle", ribbon.leftMiddleColor);
            tint("centerMiddle", ribbon.centerMiddleColor);
            tint("rightMiddle", ribbon.rightMiddleColor);
        }
        emitter->setRibbon(ribbon);
    }
    if (json.contains("trails") && json["trails"].is_object())
    {
        const nlohmann::json& blob = json["trails"];
        ParticleEmitter::TrailSettings trails = emitter->trails();
        trails.enabled = blob.value("enabled", trails.enabled);
        if (blob.contains("lifetime") && blob["lifetime"].is_number())
        {
            trails.lifetime = blob["lifetime"].get<float>();
        }
        if (blob.contains("minVertexDistance") && blob["minVertexDistance"].is_number())
        {
            trails.minVertexDistance = blob["minVertexDistance"].get<float>();
        }
        if (blob.contains("width") && blob["width"].is_number())
        {
            trails.width = blob["width"].get<float>();
        }
        trails.dieWithParticles = blob.value("dieWithParticles", trails.dieWithParticles);
        trails.sizeAffectsWidth = blob.value("sizeAffectsWidth", trails.sizeAffectsWidth);
        trails.inheritParticleColor = blob.value("inheritParticleColor", trails.inheritParticleColor);
        emitter->setTrails(trails);
    }
    {
        std::vector<ParticleEmitter::Burst> bursts;
        if (json.contains("bursts") && json["bursts"].is_array())
        {
            for (const auto& entry : json["bursts"])
            {
                ParticleEmitter::Burst burst;
                if (entry.is_object())
                {
                    burst.time = entry.value("time", 0.f);
                    const int count = entry.value("count", 0);
                    burst.countMin = entry.value("countMin", count);
                    burst.countMax = entry.value("countMax", std::max(count, burst.countMin));
                    burst.cycles = entry.value("cycles", 1);
                    burst.interval = entry.value("interval", 0.01f);
                    burst.probability = entry.value("probability", 1.f);
                }
                else if (entry.is_array() && entry.size() >= 2)
                {
                    burst.time = entry[0].get<float>();
                    burst.countMin = entry[1].get<int>();
                    burst.countMax = burst.countMin;
                }
                else
                {
                    continue;
                }
                bursts.push_back(burst);
            }
        }
        emitter->setBursts(std::move(bursts));
    }
    emitter->setColumns(json.value("columns", 1));
    emitter->setRows(json.value("rows", 1));
    emitter->setStartFrame(json.value("startFrame", 0));
    emitter->setStartFrameMax(json.value("startFrameMax", emitter->startFrame()));
    emitter->setFrameCount(json.value("frameCount", 1));
    emitter->setFps(json.value("fps", 0.f));
    emitter->setSheetLoop(json.value("sheetLoop", true));
    emitter->setLocalSpace(json.value("localSpace", false));
    emitter->setGravity(json.value("gravity", emitter->gravity()));
    emitter->setGravityEnabled(json.value("gravityEnabled", true));
    emitter->setCollide(json.value("collide", false));
    emitter->setDampen(json.value("dampen", 0.f));
    emitter->setBounce(json.value("bounce", 1.f));
    emitter->setDieOnCollision(json.value("dieOnCollision", false));
    emitter->setBillboard(json.value("billboard", true));
    if (json.contains("renderMode") && json["renderMode"].is_string())
    {
        ParticleRenderMode mode = emitter->renderMode();
        if (particleRenderModeFromName(json["renderMode"].get<std::string>(), mode))
        {
            emitter->setRenderMode(mode);
        }
    }
    emitter->setLengthScale(json.value("lengthScale", 2.f));
    emitter->setVelocityScale(json.value("velocityScale", 0.f));
    emitter->setRenderAlignment(ParticleRenderAlignment::Local);
    if (json.contains("renderAlignment") && json["renderAlignment"].is_string())
    {
        ParticleRenderAlignment alignment = ParticleRenderAlignment::Local;
        if (particleRenderAlignmentFromName(json["renderAlignment"].get<std::string>(), alignment))
        {
            emitter->setRenderAlignment(alignment);
        }
    }
    emitter->setMeshId(json.value("mesh", ""));
    emitter->setMeshCollider(ParticleMeshCollider::None);
    if (json.contains("meshCollider") && json["meshCollider"].is_string())
    {
        ParticleMeshCollider collider = emitter->meshCollider();
        if (particleMeshColliderFromName(json["meshCollider"].get<std::string>(), collider))
        {
            emitter->setMeshCollider(collider);
        }
    }
    emitter->setPrefabId(json.value("prefab", ""));
    if (json.contains("subEmitters") && json["subEmitters"].is_object())
    {
        const nlohmann::json& sub = json["subEmitters"];
        emitter->setBirthPrefab(sub.value("birth", ""));
        emitter->setBirthFollow(sub.value("birthFollow", true));
        emitter->setCollisionPrefab(sub.value("collision", ""));
        emitter->setDeathPrefab(sub.value("death", ""));
        emitter->setSubInheritVelocity(sub.value("inheritVelocity", 0.f));
        emitter->setSubInheritColor(sub.value("inheritColor", false));
        emitter->setSubEmitterLimit(sub.value("limit", ParticleEmitter::kDefaultSubEmitterLimit));
    }
    emitter->setTextureFile(json.value("texture", ""));
    emitter->setMaterialId(json.value("material", ""));
    emitter->setMaxParticles(json.value("maxParticles", emitter->maxParticles()));
    // Missing autoRandomSeed -> true. Seed policy is applied before play.
    emitter->setRandomSeed(json.value("randomSeed", static_cast<std::uint32_t>(0)));
    emitter->setAutoRandomSeed(json.value("autoRandomSeed", true));
    emitter->setPlaying(json.value("playing", true));
    {
        // Missing playMode/duration -> Loop + 0 (infinite).
        const std::string modeName = toLower(json.value("playMode", "loop"));
        emitter->setPlayMode(
            modeName == "once" ? ParticlePlayMode::Once : ParticlePlayMode::Loop);
        emitter->setDuration(json.value("duration", 0.f));
    }
    const std::string shapeName = toLower(json.value("emissionShape", "point"));
    if (shapeName == "sphere")
    {
        emitter->setEmissionShape(EmissionShape::Sphere);
    }
    else if (shapeName == "box")
    {
        emitter->setEmissionShape(EmissionShape::Box);
    }
    else if (shapeName == "cone")
    {
        emitter->setEmissionShape(EmissionShape::Cone);
    }
    else if (shapeName == "circle")
    {
        emitter->setEmissionShape(EmissionShape::Circle);
    }
    else if (shapeName == "line")
    {
        emitter->setEmissionShape(EmissionShape::Line);
    }
    else
    {
        emitter->setEmissionShape(EmissionShape::Point);
    }
    emitter->setCircleRadius(json.value("circleRadius", emitter->circleRadius()));
    emitter->setRadiusThickness(json.value("radiusThickness", emitter->radiusThickness()));
    emitter->setArcDeg(json.value("arc", emitter->arcDeg()));
    emitter->setArcSpeed(json.value("arcSpeed", emitter->arcSpeed()));
    if (json.contains("arcMode") && json["arcMode"].is_string())
    {
        CircleArcMode arcMode = emitter->arcMode();
        if (circleArcModeFromName(json["arcMode"].get<std::string>(), arcMode))
        {
            emitter->setArcMode(arcMode);
        }
    }
    emitter->setSphereRadius(json.value("sphereRadius", emitter->sphereRadius()));
    if (readVec3(json, "boxExtents", value))
    {
        emitter->setBoxExtents(value);
    }
    emitter->setConeAngleDeg(json.value("coneAngleDeg", emitter->coneAngleDeg()));
    emitter->setConeRadius(json.value("coneRadius", emitter->coneRadius()));
    emitter->setConeLength(json.value("coneLength", emitter->coneLength()));
    const std::string shading = toLower(json.value("shading", json.value("blend", "alpha")));
    if (shading == "additive")
    {
        emitter->setShading(ParticleShading::Additive);
    }
    else if (shading == "opaque" || shading == "flat")
    {
        emitter->setShading(ParticleShading::Opaque);
    }
    else if (shading == "multiply")
    {
        emitter->setShading(ParticleShading::Multiply);
    }
    else if (shading == "subtract")
    {
        emitter->setShading(ParticleShading::Subtract);
    }
    else
    {
        emitter->setShading(ParticleShading::Alpha);
    }
    emitter->setShader(json.value("shader", "particle"));
    node.attach(std::move(emitter));
    return true;
}

MH_SCENE_NOINLINE bool loadSpriteObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto sprite = std::make_unique<Sprite>();
    sprite->setTextureFile(json.value("texture", ""));
    sprite->setBillboard(json.value("billboard", true));
    sprite->setSortingOrder(json.value("sortingOrder", 0));
    sprite->setYSort(json.value("ySort", false));
    sprite->setSize(json.value("size", sprite->size()));
    if (json.contains("pixelsPerUnit") && json["pixelsPerUnit"].is_number())
    {
        sprite->setPixelsPerUnit(json["pixelsPerUnit"].get<float>());
    }
    if (json.contains("crisp") && json["crisp"].is_boolean())
    {
        sprite->setCrisp(json["crisp"].get<bool>());
    }
    vector3 value;
    if (readVec3(json, "color", value))
    {
        sprite->setColor(value);
    }
    if (json.contains("spriteFx") && json["spriteFx"].is_array())
    {
        sprite->clearFx();
        int slot = 0;
        for (const auto& entry : json["spriteFx"])
        {
            if (slot >= Sprite::kMaxSpriteFx)
            {
                break;
            }
            if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
            {
                continue;
            }
            const std::string fxName = entry["name"].get<std::string>();
            const SpriteFx fxId = Sprite::fxFromName(fxName.c_str());
            if (fxId == SpriteFx::None && fxName != "none")
            {
                continue;
            }
            float amount = 1.f;
            float speed = 1.f;
            if (entry.contains("amount") && entry["amount"].is_number())
            {
                amount = entry["amount"].get<float>();
            }
            if (entry.contains("speed") && entry["speed"].is_number())
            {
                speed = entry["speed"].get<float>();
            }
            sprite->setFx(slot, fxId, amount, speed);
            ++slot;
        }
    }
    if (readVec3(json, "fxColor", value))
    {
        sprite->setFxColor(value);
    }
    sprite->setFlipX(json.value("flipX", false));
    sprite->setFlipY(json.value("flipY", false));
    sprite->setColumns(json.value("columns", 1));
    sprite->setRows(json.value("rows", 1));
    sprite->setStartFrame(json.value("startFrame", 0));
    sprite->setFrameCount(json.value("frameCount", 1));
    sprite->setFps(json.value("fps", sprite->fps()));
    sprite->setLoop(json.value("loop", true));
    sprite->setPlaying(json.value("playing", true));
    sprite->setFrame(json.value("frame", sprite->startFrame()));
    if (json.contains("clips") && json["clips"].is_array())
    {
        for (const auto& entry : json["clips"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            SpriteClip clip;
            clip.name = entry.value("name", "");
            clip.startFrame = entry.value("startFrame", 0);
            clip.frameCount = entry.value("frameCount", 1);
            // Its own fps and loop, when it has them: else the sprite's.
            if (entry.contains("fps") && entry["fps"].is_number())
            {
                clip.fps = entry["fps"].get<float>();
            }
            if (entry.contains("loop") && entry["loop"].is_boolean())
            {
                clip.loop = entry["loop"].get<bool>() ? 1 : 0;
            }
            if (entry.contains("events") && entry["events"].is_array())
            {
                for (const auto& event : entry["events"])
                {
                    if (event.is_object() && event.contains("frame") && event["frame"].is_number())
                    {
                        clip.events.push_back({event["frame"].get<int>(), event.value("message", "")});
                    }
                }
            }
            sprite->setClip(clip);
        }
    }
    if (json.contains("pivot") && json["pivot"].is_array() && json["pivot"].size() == 2 && json["pivot"][0].is_number() &&
        json["pivot"][1].is_number())
    {
        sprite->setPivot(json["pivot"][0].get<float>(), json["pivot"][1].get<float>());
    }
    const std::string activeClip = json.value("clip", "");
    if (!activeClip.empty() && sprite->playClip(activeClip))
    {
        sprite->setFrame(json.value("frame", sprite->startFrame()));
        sprite->setPlaying(json.value("playing", true));
    }
    const std::string shading = toLower(json.value("shading", "alpha"));
    if (shading == "additive")
    {
        sprite->setShading(ParticleShading::Additive);
    }
    else if (shading == "opaque" || shading == "flat")
    {
        sprite->setShading(ParticleShading::Opaque);
    }
    else if (shading == "multiply")
    {
        sprite->setShading(ParticleShading::Multiply);
    }
    else
    {
        sprite->setShading(ParticleShading::Alpha);
    }
    node.attach(std::move(sprite));
    return true;
}

MH_SCENE_NOINLINE bool loadTilemapObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto map = std::make_unique<Tilemap>();
    map->setTextureFile(json.value("texture", ""));
    map->setColumns(json.value("columns", 1));
    map->setRows(json.value("rows", 1));
    map->setTileSize(json.value("tileSize", map->tileSize()));
    if (json.contains("crisp") && json["crisp"].is_boolean())
    {
        map->setCrisp(json["crisp"].get<bool>());
    }
    map->setMapSize(json.value("width", map->width()), json.value("height", map->height()));
    map->setSortingOrder(json.value("sortingOrder", 0));
    // A large map keeps its cells as runs: a tile and how many cells in a row have it.
    if (json.contains("cellRuns") && json["cellRuns"].is_array())
    {
        std::vector<int> cells;
        const std::size_t wanted = static_cast<std::size_t>(map->width()) * static_cast<std::size_t>(map->height());
        cells.reserve(wanted);
        const nlohmann::json& runs = json["cellRuns"];
        for (std::size_t i = 0; i + 1 < runs.size() && cells.size() < wanted; i += 2)
        {
            const int tile = runs[i].is_number() ? static_cast<int>(runs[i].get<double>()) : -1;
            const double count = runs[i + 1].is_number() ? runs[i + 1].get<double>() : 0.0;
            for (double c = 0.0; c < count && cells.size() < wanted; c += 1.0)
            {
                cells.push_back(tile);
            }
        }
        cells.resize(wanted, -1);
        map->setCells(cells);
    }
    if (json.contains("terrains") && json["terrains"].is_array())
    {
        std::vector<TilemapTerrain> terrains;
        for (const auto& entry : json["terrains"])
        {
            if (entry.is_object())
            {
                terrains.push_back({entry.value("name", ""), entry.value("firstTile", 0), entry.value("tiles", 16)});
            }
        }
        map->setTerrains(std::move(terrains));
    }
    if (json.contains("animations") && json["animations"].is_array())
    {
        std::vector<TilemapAnimation> animations;
        for (const auto& entry : json["animations"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            TilemapAnimation animation;
            animation.tile = entry.value("tile", -1);
            animation.fps = entry.value("fps", animation.fps);
            if (entry.contains("frames") && entry["frames"].is_array())
            {
                for (const auto& frame : entry["frames"])
                {
                    if (frame.is_number())
                    {
                        animation.frames.push_back(static_cast<int>(frame.get<double>()));
                    }
                }
            }
            animations.push_back(std::move(animation));
        }
        map->setAnimations(std::move(animations));
    }
    const auto tileList = [&json](const char* key) {
        std::vector<int> tiles;
        if (json.contains(key) && json[key].is_array())
        {
            for (const auto& tile : json[key])
            {
                if (tile.is_number())
                {
                    tiles.push_back(static_cast<int>(tile.get<double>()));
                }
            }
        }
        return tiles;
    };
    map->setSolidTiles(tileList("solid"));
    map->setOneWayTiles(tileList("oneWay"));
    if (json.contains("slopes") && json["slopes"].is_array())
    {
        std::vector<TilemapSlope> slopes;
        for (const auto& entry : json["slopes"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            TilemapSlope slope;
            slope.tile = entry.value("tile", -1);
            slope.left = entry.value("left", slope.left);
            slope.right = entry.value("right", slope.right);
            slope.ceiling = entry.value("ceiling", false);
            slopes.push_back(slope);
        }
        map->setSlopes(std::move(slopes));
    }
    map->setCollisionDepth(json.value("collisionDepth", 0.f));
    map->setCollision(toLower(json.value("collision", "none")) == "solid" ? TilemapCollision::Solid : TilemapCollision::None);
    if (json.contains("cells") && json["cells"].is_array())
    {
        std::vector<int> cells;
        cells.reserve(json["cells"].size());
        for (const auto& entry : json["cells"])
        {
            if (entry.is_number_integer())
            {
                cells.push_back(entry.get<int>());
            }
            else if (entry.is_number())
            {
                cells.push_back(static_cast<int>(entry.get<float>()));
            }
            else
            {
                cells.push_back(-1);
            }
        }
        map->setCells(cells);
    }
    // The layers over the first, each with its cells as the first has them: whole, or as runs.
    if (json.contains("layers") && json["layers"].is_array())
    {
        const nlohmann::json& layers = json["layers"];
        const std::size_t wanted = static_cast<std::size_t>(map->width()) * static_cast<std::size_t>(map->height());
        map->setLayerCount(1 + static_cast<int>(std::min<std::size_t>(layers.size(), static_cast<std::size_t>(Tilemap::kMaxLayers - 1))));
        for (int layer = 1; layer < map->layerCount(); ++layer)
        {
            const nlohmann::json& entry = layers[static_cast<std::size_t>(layer - 1)];
            if (!entry.is_object())
            {
                continue;
            }
            std::vector<int> cells;
            cells.reserve(wanted);
            if (entry.contains("cellRuns") && entry["cellRuns"].is_array())
            {
                const nlohmann::json& runs = entry["cellRuns"];
                for (std::size_t i = 0; i + 1 < runs.size() && cells.size() < wanted; i += 2)
                {
                    const int tile = runs[i].is_number() ? static_cast<int>(runs[i].get<double>()) : -1;
                    const double count = runs[i + 1].is_number() ? runs[i + 1].get<double>() : 0.0;
                    for (double c = 0.0; c < count && cells.size() < wanted; c += 1.0)
                    {
                        cells.push_back(tile);
                    }
                }
            }
            else if (entry.contains("cells") && entry["cells"].is_array())
            {
                for (const auto& cell : entry["cells"])
                {
                    if (cells.size() >= wanted)
                    {
                        break;
                    }
                    cells.push_back(cell.is_number() ? static_cast<int>(cell.get<double>()) : -1);
                }
            }
            cells.resize(wanted, -1);
            map->setLayerCells(layer, cells);
            // `name` and `hidden` are how an entry had them once.
            for (const char* key : {"layerName", "name"})
            {
                if (entry.contains(key) && entry[key].is_string())
                {
                    map->setLayerName(layer, entry[key].get<std::string>());
                    break;
                }
            }
            bool hidden = false;
            for (const char* key : {"layerHidden", "hidden"})
            {
                hidden = hidden || (entry.contains(key) && entry[key].is_boolean() && entry[key].get<bool>());
            }
            map->setLayerVisible(layer, !hidden);
        }
    }
    // The first layer's name and whether it is drawn are with the map's own fields.
    if (json.contains("layerName") && json["layerName"].is_string())
    {
        map->setLayerName(0, json["layerName"].get<std::string>());
    }
    map->setLayerVisible(0, !(json.contains("layerHidden") && json["layerHidden"].is_boolean() && json["layerHidden"].get<bool>()));
    node.attach(std::move(map));
    return true;
}

MH_SCENE_NOINLINE bool loadColliderObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)untexturedMaterial;
    const std::string shapeName = toLower(json.value("shape", "box"));
    if (shapeName == "heightfield")
    {
        // Samples are runtime-only (Terrain regenerates). Standalone HF JSON is not supported.
        logError("Collider shape 'heightfield' cannot be loaded from JSON; use a terrain object");
        return true;
    }
    if (shapeName != "box" && shapeName != "sphere" && shapeName != "capsule" && shapeName != "mesh")
    {
        logError("Collider shape '%s' is not supported", shapeName.c_str());
        return true;
    }

    auto collider = std::make_unique<Collider>();
    if (shapeName == "sphere")
    {
        collider->setShape(ColliderShape::Sphere);
    }
    else if (shapeName == "capsule")
    {
        collider->setShape(ColliderShape::Capsule);
    }
    else if (shapeName == "mesh")
    {
        collider->setShape(ColliderShape::Mesh);
    }
    vector3 halfExtents;
    if (readVec3(json, "halfExtents", halfExtents))
    {
        collider->setHalfExtents(halfExtents);
    }
    if (json.contains("radius"))
    {
        collider->setRadius(json.value("radius", collider->radius()));
    }
    if (json.contains("height"))
    {
        collider->setHeight(json.value("height", collider->height()));
    }
    const std::string motion = toLower(json.value("motion", "static"));
    if (motion == "kinematic")
    {
        collider->setMotionType(MotionType::Kinematic);
    }
    else if (motion == "dynamic")
    {
        collider->setMotionType(MotionType::Dynamic);
    }
    collider->setTrigger(json.value("isTrigger", false));
    collider->setFriction(json.value("friction", collider->friction()));
    collider->setRestitution(json.value("restitution", collider->restitution()));
    if (json.contains("layer"))
    {
        collider->setLayer(json.value("layer", kLayerDefault));
    }
    vector3 center;
    if (readVec3(json, "center", center))
    {
        collider->setCenter(center);
    }
    vector3 rotation;
    if (readVec3(json, "rotation", rotation))
    {
        collider->setEulerDegrees(rotation);
    }
    if (shapeName == "mesh")
    {
        const std::string meshId = json.value("mesh", "");
        Mesh* mesh = nullptr;
        if (!meshId.empty())
        {
            const auto meshIt = catalog.meshes.find(meshId);
            if (meshIt == catalog.meshes.end())
            {
                logError("Collider mesh '%s' is not in the scene", meshId.c_str());
            }
            else
            {
                mesh = meshIt->second;
            }
        }
        const bool coarse = json.value("meshCoarse", false);
        if (coarse && mesh && catalog.coarseMesh)
        {
            if (Mesh* form = catalog.coarseMesh(meshId))
            {
                mesh = form;
            }
        }
        collider->setCollisionMesh(meshId, mesh);
        collider->setCollisionMeshCoarse(coarse);
    }
    if (json.contains("mass") && json["mass"].is_number())
    {
        const float mass = json["mass"].get<float>();
        if (mass > 0.f)
        {
            collider->setMassOverride(mass);
        }
    }
    collider->setContactReports(json.contains("contactReports") && json["contactReports"].is_boolean() && json["contactReports"].get<bool>());
    if (json.contains("ccd"))
    {
        collider->setCcd(json.value("ccd", false));
    }
    if (json.contains("lockRotationX"))
    {
        collider->setLockRotation(0, json.value("lockRotationX", false));
    }
    if (json.contains("lockRotationY"))
    {
        collider->setLockRotation(1, json.value("lockRotationY", false));
    }
    if (json.contains("lockRotationZ"))
    {
        collider->setLockRotation(2, json.value("lockRotationZ", false));
    }
    collider->setPlanar(json.value("planar", false));
    collider->setOneWay(json.value("oneWay", false));
    node.attach(std::move(collider));
    return true;
}

MH_SCENE_NOINLINE bool loadCharacterObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto character = std::make_unique<CharacterController>();
    if (json.contains("radius"))
    {
        character->setRadius(json.value("radius", character->radius()));
    }
    if (json.contains("height"))
    {
        character->setHeight(json.value("height", character->height()));
    }
    if (json.contains("maxSlope"))
    {
        character->setMaxSlopeDegrees(json.value("maxSlope", character->maxSlopeDegrees()));
    }
    if (json.contains("layer"))
    {
        character->setLayer(json.value("layer", kLayerCharacters));
    }
    character->setPlanar(json.value("planar", false));
    node.attach(std::move(character));
    return true;
}

MH_SCENE_NOINLINE bool loadSoftBodyObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto soft = std::make_unique<SoftBody>();
    soft->setMass(json.value("mass", soft->mass()));
    soft->setStiffness(json.value("stiffness", soft->stiffness()));
    soft->setVolumeStiffness(json.value("volumeStiffness", soft->volumeStiffness()));
    soft->setDamping(json.value("damping", soft->damping()));
    soft->setFriction(json.value("friction", soft->friction()));
    soft->setBounce(json.value("bounce", soft->bounce()));
    soft->setGravityScale(json.value("gravityScale", soft->gravityScale()));
    soft->setResolution(json.value("resolution", soft->resolution()));
    soft->setIterations(json.value("iterations", soft->iterations()));
    soft->setLayer(json.value("layer", soft->layer()));
    node.attach(std::move(soft));
    return true;
}

MH_SCENE_NOINLINE bool loadClothObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto cloth = std::make_unique<Cloth>();
    cloth->setTube(toLower(json.value("shape", "sheet")) == "tube");
    cloth->setWidth(json.value("width", cloth->width()));
    cloth->setHeight(json.value("height", cloth->height()));
    cloth->setTopRadius(json.value("topRadius", cloth->topRadius()));
    cloth->setBottomRadius(json.value("bottomRadius", cloth->bottomRadius()));
    cloth->setColumns(json.value("columns", cloth->columns()));
    cloth->setRows(json.value("rows", cloth->rows()));
    ClothPin pin = cloth->pin();
    if (json.contains("pin") && json["pin"].is_string() &&
        !clothPinFromName(toLower(json["pin"].get<std::string>()).c_str(), pin))
    {
        logError("Cloth: unknown pin '%s'; keeping top", json["pin"].get<std::string>().c_str());
    }
    cloth->setPin(pin);
    cloth->setStiffness(json.value("stiffness", cloth->stiffness()));
    cloth->setBendStiffness(json.value("bendStiffness", cloth->bendStiffness()));
    cloth->setDamping(json.value("damping", cloth->damping()));
    cloth->setGravityScale(json.value("gravityScale", cloth->gravityScale()));
    cloth->setFriction(json.value("friction", cloth->friction()));
    cloth->setThickness(json.value("thickness", cloth->thickness()));
    cloth->setIterations(json.value("iterations", cloth->iterations()));
    cloth->setLayer(json.value("layer", cloth->layer()));
    vector3 wind;
    if (readVec3(json, "wind", wind))
    {
        cloth->setWind(wind);
    }
    cloth->setWindDrag(json.value("windDrag", cloth->windDrag()));
    cloth->setGust(json.value("gust", cloth->gust()));
    cloth->setMaterialId(json.value("material", ""));
    node.attach(std::move(cloth));
    return true;
}

MH_SCENE_NOINLINE bool loadSwarmObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto swarm = std::make_unique<Swarm>();
    vector3 value;
    if (readVec3(json, "extents", value))
    {
        swarm->setExtents(value);
    }
    swarm->setCellSize(json.value("cellSize", swarm->cellSize()));
    swarm->setCapacity(json.value("capacity", swarm->capacity()));
    swarm->setTotalLimit(json.value("totalLimit", 0));
    swarm->setAgentRadius(json.value("agentRadius", swarm->agentRadius()));
    swarm->setAgentHeight(json.value("agentHeight", swarm->agentHeight()));
    swarm->setAgentSpeed(json.value("agentSpeed", swarm->agentSpeed()));
    swarm->setSpeedVariation(json.value("speedVariation", swarm->speedVariation()));
    swarm->setAcceleration(json.value("acceleration", swarm->acceleration()));
    swarm->setStepHeight(json.value("stepHeight", swarm->stepHeight()));
    swarm->setClimbSpeed(json.value("climbSpeed", swarm->climbSpeed()));
    swarm->setClimbCost(json.value("climbCost", swarm->climbCost()));
    swarm->setPatience(json.value("patience", 0.f));
    swarm->setCrowdCost(json.value("crowdCost", swarm->crowdCost()));
    swarm->setOverClimbCost(json.value("overClimbCost", swarm->overClimbCost()));
    swarm->setPileSlope(json.value("pileSlope", swarm->pileSlope()));
    swarm->setAgentHealth(json.value("agentHealth", swarm->agentHealth()));
    swarm->setCorpseSeconds(json.value("corpseSeconds", swarm->corpseSeconds()));
    swarm->setRagdolls(json.value("ragdolls", swarm->ragdolls()));
    if (json.contains("statuses") && json["statuses"].is_array())
    {
        std::vector<SwarmStatusType> types;
        for (const auto& entry : json["statuses"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            SwarmStatusType type;
            type.name = entry.value("name", "");
            type.speed = entry.value("speed", 1.f);
            type.damage = entry.value("damage", 0.f);
            type.linger = entry.value("linger", 0.5f);
            type.emitter = entry.value("emitter", "");
            type.rate = entry.value("rate", 8.f);
            type.spread = entry.value("spread", 0.f);
            type.spreadSeconds = entry.value("spreadSeconds", 3.f);
            type.tintAmount = entry.value("tintAmount", 0.f);
            type.attack = entry.value("attack", 1.f);
            if (entry.contains("tint") && entry["tint"].is_array() && entry["tint"].size() == 3 && entry["tint"][0].is_number() &&
                entry["tint"][1].is_number() && entry["tint"][2].is_number())
            {
                type.tint = vector3{entry["tint"][0].get<float>(), entry["tint"][1].get<float>(), entry["tint"][2].get<float>()};
            }
            types.push_back(std::move(type));
        }
        swarm->setStatusTypes(std::move(types));
    }
    swarm->setNavAreas(json.value("navAreas", true));
    swarm->setNavMesh(json.contains("navMesh") && json["navMesh"].is_boolean() && json["navMesh"].get<bool>());
    swarm->setAgentDamage(json.value("agentDamage", swarm->agentDamage()));
    swarm->setAttackReach(json.value("attackReach", swarm->attackReach()));
    swarm->setAttackSeconds(json.value("attackSeconds", 0.f));
    swarm->setAttackStrike(json.value("attackStrike", 0.5f));
    swarm->setAttackClip(json.value("attackClip", ""));
    if (readVec3(json, "goal", value))
    {
        swarm->setGoal(value);
    }
    swarm->setMaterialId(json.value("material", ""));
    swarm->setModel(json.value("mesh", ""), json.value("walkClip", ""), json.value("deathClip", ""));
    if (json.contains("variants") && json["variants"].is_array())
    {
        // More models: a mesh id, or {"mesh", "material"}.
        std::vector<SwarmVariant> variants;
        for (const auto& entry : json["variants"])
        {
            SwarmVariant variant;
            if (entry.is_string())
            {
                variant.meshId = entry.get<std::string>();
            }
            else if (entry.is_object())
            {
                variant.meshId = entry.value("mesh", "");
                variant.materialId = entry.value("material", "");
            }
            if (!variant.meshId.empty())
            {
                variants.push_back(std::move(variant));
            }
        }
        swarm->setVariants(std::move(variants));
    }
    swarm->setPoseCount(json.value("poseCount", swarm->poseCount()));
    swarm->setModelScale(json.value("modelScale", swarm->modelScale()));
    swarm->setModelYaw(json.value("modelYaw", swarm->modelYaw()));
    swarm->setSizeVariation(json.value("sizeVariation", swarm->sizeVariation()));
    swarm->setWalkRate(json.value("walkRate", swarm->walkRate()));
    swarm->setLodDistance(json.value("lodDistance", swarm->lodDistance()));
    swarm->setDrawDistance(json.value("drawDistance", swarm->drawDistance()));
    swarm->setCastShadows(json.value("castShadows", swarm->castShadows()));
    swarm->setAnimationDistance(json.value("animationDistance", swarm->animationDistance()));
    swarm->setFarPoses(json.value("farPoses", swarm->farPoses()));
    swarm->setShadowDistance(json.value("shadowDistance", swarm->shadowDistance()));
    std::vector<SwarmSpawn> spawns;
    if (json.contains("spawn") && json["spawn"].is_array())
    {
        for (const auto& entry : json["spawn"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            SwarmSpawn batch;
            readVec3(entry, "center", batch.center);
            readVec3(entry, "halfSize", batch.halfSize);
            batch.count = entry.value("count", 0);
            spawns.push_back(batch);
        }
    }
    swarm->setInitialSpawns(std::move(spawns));
    node.attach(std::move(swarm));
    return true;
}

MH_SCENE_NOINLINE bool loadVirtualGeometryObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto virtualGeometry = std::make_unique<VirtualGeometry>();
    virtualGeometry->setMeshId(json.value("mesh", ""));
    std::vector<std::string> materials;
    if (json.contains("materials") && json["materials"].is_array())
    {
        for (const auto& entry : json["materials"])
        {
            materials.push_back(entry.is_string() ? entry.get<std::string>() : std::string());
        }
    }
    virtualGeometry->setMaterialIds(std::move(materials));
    virtualGeometry->setPixelError(json.value("pixelError", 1.f));
    virtualGeometry->setCastShadows(json.value("castShadows", true));
    // The keys a mesh has for the same things.
    virtualGeometry->setDissolve(json.value("dissolve", 0.f));
    {
        const std::string styleName = toLower(json.value("dissolveStyle", "points"));
        virtualGeometry->setDissolveStyle(
            styleName == "edge"     ? DissolveStyle::Edge
            : styleName == "chunks" ? DissolveStyle::Chunks
            : styleName == "sweep"  ? DissolveStyle::Sweep
            : styleName == "noise"  ? DissolveStyle::Noise
                                    : DissolveStyle::Points);
        vector3 colour;
        if (readVec3(json, "dissolveEdge", colour))
        {
            virtualGeometry->setDissolveEdgeColor(colour);
        }
        virtualGeometry->setHighlight(json.value("highlight", 0.f));
        if (readVec3(json, "highlightColor", colour))
        {
            virtualGeometry->setHighlightColor(colour);
        }
        virtualGeometry->setOutline(json.contains("outline") && json["outline"].is_boolean() && json["outline"].get<bool>());
        if (readVec3(json, "outlineColor", colour))
        {
            virtualGeometry->setOutlineColor(colour);
        }
    }
    node.attach(std::move(virtualGeometry));
    return true;
}

MH_SCENE_NOINLINE bool loadDestructibleObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto made = std::make_unique<Destructible>();
    made->setSource(json.value("source", "pieces") == "cut" ? DestructibleSource::Cut : DestructibleSource::Pieces);
    made->setMeshId(json.value("mesh", ""));
    std::vector<std::string> materials;
    if (json.contains("materials") && json["materials"].is_array())
    {
        for (const auto& entry : json["materials"])
        {
            materials.push_back(entry.is_string() ? entry.get<std::string>() : std::string());
        }
    }
    made->setMaterialIds(std::move(materials));
    vector3 cell = made->cell();
    if (readVec3(json, "cell", cell))
    {
        made->setCell(cell);
    }
    const auto number = [&json](const char* key, float fallback) {
        return json.contains(key) && json[key].is_number() ? json[key].get<float>() : fallback;
    };
    made->setBlockHealth(number("blockHealth", made->blockHealth()));
    made->setDensity(number("density", made->density()));
    made->setFloorHeight(number("floorHeight", made->floorHeight()));
    made->setAnchorHeight(number("anchorHeight", made->anchorHeight()));
    made->setMaxSpan(static_cast<int>(number("maxSpan", static_cast<float>(made->maxSpan()))));
    made->setDestroyedShare(number("destroyedShare", made->destroyedShare()));
    made->setWarning(number("warning", made->warning()));
    made->setChunkSize(number("chunkSize", made->chunkSize()));
    made->setSmallChunkMass(number("smallChunkMass", made->smallChunkMass()));
    made->setInsideMaterialId(json.value("insideMaterial", ""));
    made->setInsideUvScale(number("insideUvScale", made->insideUvScale()));
    made->setFragments(static_cast<int>(number("fragments", static_cast<float>(made->fragments()))));
    made->setRubble(!(json.contains("rubble") && json["rubble"].is_boolean() && !json["rubble"].get<bool>()));
    made->setRubbleSpeed(number("rubbleSpeed", made->rubbleSpeed()));
    made->setShatterSpeed(number("shatterSpeed", made->shatterSpeed()));
    made->setChunkDamage(json.contains("chunkDamage") && json["chunkDamage"].is_boolean() && json["chunkDamage"].get<bool>());
    made->setBreakEffect(json.value("breakEffect", ""));
    made->setCollapseEffect(json.value("collapseEffect", ""));
    made->setImpactEffect(json.value("impactEffect", ""));
    made->setEffectSeconds(number("effectSeconds", made->effectSeconds()));
    const auto layerOf = [&json](const char* key, std::uint32_t fallback) {
        return json.contains(key) && json[key].is_number_unsigned() ? json[key].get<std::uint32_t>() : fallback;
    };
    made->setLayer(layerOf("layer", made->layer()));
    made->setChunkLayer(layerOf("chunkLayer", made->chunkLayer()));
    made->setSmallChunkLayer(layerOf("smallChunkLayer", made->smallChunkLayer()));
    // What had broken when the scene was written: put when the destructible is built.
    if (json.contains("broken") && json["broken"].is_object())
    {
        made->setBrokenState(json["broken"].dump());
    }
    node.attach(std::move(made));
    return true;
}

MH_SCENE_NOINLINE bool loadMeshInstancesObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto copies = std::make_unique<MeshInstances>();
    copies->setMeshId(json.value("mesh", ""));
    std::vector<std::string> materials;
    if (json.contains("materials") && json["materials"].is_array())
    {
        for (const auto& entry : json["materials"])
        {
            materials.push_back(entry.is_string() ? entry.get<std::string>() : std::string());
        }
    }
    copies->setMaterialIds(std::move(materials));
    copies->setCastShadows(json.value("castShadows", true));
    // Nine numbers a copy: position, rotation in degrees (as a node's), scale.
    if (json.contains("instances") && json["instances"].is_array())
    {
        const auto& numbers = json["instances"];
        std::vector<MeshInstance> list;
        list.reserve(numbers.size() / 9);
        float values[9];
        std::size_t held = 0;
        for (const auto& entry : numbers)
        {
            values[held++] = entry.is_number() ? entry.get<float>() : 0.f;
            if (held == 9)
            {
                MeshInstance copy;
                copy.position = {values[0], values[1], values[2]};
                copy.rotation = quaternion::fromEulerYXZ({values[3], values[4], values[5]});
                copy.scale = {values[6], values[7], values[8]};
                list.push_back(copy);
                held = 0;
            }
        }
        copies->setInstances(std::move(list));
    }
    node.attach(std::move(copies));
    return true;
}

MH_SCENE_NOINLINE bool loadNavigationObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto navigation = std::make_unique<Navigation>();
    if (json.contains("size") && json["size"].is_array() && json["size"].size() >= 2 &&
        json["size"][0].is_number() && json["size"][1].is_number())
    {
        navigation->setSize(vector2{json["size"][0].get<float>(), json["size"][1].get<float>()});
    }
    navigation->setCellSize(json.value("cellSize", navigation->cellSize()));
    navigation->setAgentRadius(json.value("agentRadius", navigation->agentRadius()));
    navigation->setAgentHeight(json.value("agentHeight", navigation->agentHeight()));
    navigation->setStepHeight(json.value("stepHeight", navigation->stepHeight()));
    navigation->setProbeUp(json.value("probeUp", navigation->probeUp()));
    navigation->setProbeDown(json.value("probeDown", navigation->probeDown()));
    navigation->setLayerMask(json.value("layerMask", navigation->layerMask()));
    navigation->setBakeOnStart(json.value("bakeOnStart", true));
    navigation->setPlane(toLower(json.value("plane", "xz")) == "xy" ? NavPlane::XY : NavPlane::XZ);
    navigation->setMethod(toLower(json.value("method", "mesh")) == "grid" ? NavMethod::Grid : NavMethod::Mesh);
    navigation->setBakeInBackground(json.value("background", false));
    node.attach(std::move(navigation));
    return true;
}

MH_SCENE_NOINLINE bool loadNavAgentObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto agent = std::make_unique<NavAgent>();
    agent->setSpeed(json.value("speed", agent->speed()));
    agent->setStoppingDistance(json.value("stoppingDistance", agent->stoppingDistance()));
    agent->setTurnSpeed(json.value("turnSpeed", agent->turnSpeed()));
    agent->setRadius(json.value("radius", agent->radius()));
    agent->setAvoidance(json.value("avoidance", true));
    agent->setAvoidLayers(json.value("avoidLayers", kLayerAll));
    node.attach(std::move(agent));
    return true;
}

MH_SCENE_NOINLINE bool loadCityBuilderObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto builder = std::make_unique<CityBuilder>();
    builder->setSeed(json.value("seed", builder->seed()));
    builder->setRandomSeed(json.value("randomSeed", false));
    builder->setCellSize(json.value("cellSize", builder->cellSize()));
    builder->setGrid(json.value("width", builder->gridWidth()), json.value("depth", builder->gridDepth()));
    builder->setAvenues(json.value("avenueEvery", builder->avenueEvery()), json.value("avenueWidth", builder->avenueWidth()));
    builder->setBlockSize(json.value("blockMin", builder->blockMin()), json.value("blockMax", builder->blockMax()));
    builder->setRingRoad(json.value("ringRoad", true));
    builder->setParkChance(json.value("parkChance", builder->parkChance()));
    builder->setEmptyChance(json.value("emptyChance", 0.f));
    builder->setGenerateOnStart(json.value("generateOnStart", false));
    builder->setStamp(json.value("stamp", true));
    builder->setRoad(json.value("road", ""));
    builder->setRoadStraight(json.value("roadStraight", ""));
    builder->setRoadCorner(json.value("roadCorner", ""));
    builder->setRoadTee(json.value("roadTee", ""));
    builder->setRoadCross(json.value("roadCross", ""));
    builder->setRoadEnd(json.value("roadEnd", ""));
    if (json.contains("buildings") && json["buildings"].is_array())
    {
        std::vector<CityBuildingEntry> buildings;
        for (const auto& row : json["buildings"])
        {
            if (!row.is_object())
            {
                continue;
            }
            CityBuildingEntry entry;
            entry.prefab = row.value("prefab", "");
            entry.width = row.value("width", 1);
            entry.depth = row.value("depth", 1);
            entry.weight = row.value("weight", 1.f);
            entry.centerMin = row.value("centerMin", 0.f);
            entry.centerMax = row.value("centerMax", 1.f);
            entry.park = row.value("park", false);
            entry.heightMin = row.value("heightMin", 1.f);
            entry.heightMax = row.value("heightMax", entry.heightMin);
            entry.district = row.value("district", "");
            buildings.push_back(std::move(entry));
        }
        builder->setBuildings(std::move(buildings));
    }
    builder->setFollowTerrain(json.value("followTerrain", false));
    if (json.contains("districts") && json["districts"].is_array())
    {
        std::vector<CityDistrictEntry> districts;
        for (const auto& row : json["districts"])
        {
            if (!row.is_object())
            {
                continue;
            }
            CityDistrictEntry entry;
            entry.name = row.value("name", "");
            entry.x = row.value("x", 0.f);
            entry.z = row.value("z", 0.f);
            entry.radius = row.value("radius", 0.f);
            districts.push_back(std::move(entry));
        }
        builder->setDistricts(std::move(districts));
    }
    node.attach(std::move(builder));
    return true;
}

MH_SCENE_NOINLINE bool loadDungeonBuilderObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto builder = std::make_unique<DungeonBuilder>();
    builder->setSeed(json.value("seed", builder->seed()));
    builder->setRandomSeed(json.value("randomSeed", false));
    builder->setCellSize(json.value("cellSize", builder->cellSize()));
    builder->setRoomCount(json.value("roomCount", builder->roomCount()));
    builder->setAttempts(json.value("attempts", builder->attempts()));
    builder->setGenerateOnStart(json.value("generateOnStart", false));
    builder->setStamp(json.value("stamp", false));
    builder->setStartRoom(json.value("startRoom", ""));
    builder->setEndRoom(json.value("endRoom", ""));
    builder->setDoorCap(json.value("doorCap", ""));
    builder->setDoorway(json.value("doorway", ""));
    builder->setFloors(json.value("floors", 1));
    builder->setFloorHeight(json.value("floorHeight", builder->floorHeight()));
    builder->setStairs(json.value("stairs", ""));
    builder->setShareWalls(json.value("shareWalls", false));
    builder->setInstanced(json.value("instanced", false));
    builder->setTiles3d(json.value("tiles3d", false));
    builder->setFloorPrefab(json.value("floorPrefab", ""));
    builder->setWallPrefab(json.value("wallPrefab", ""));
    builder->setWallPrefix(json.value("wallPrefix", "Wall"));
    builder->setWallAuto(json.value("wallAuto", false));
    builder->setDoorTile(json.value("doorTile", -1));
    builder->setCorridorDoor(json.value("corridorDoor", ""));
    builder->setDoorPrefix(json.value("doorPrefix", "Door"));
    {
        const std::string model = toLower(json.value("model", "prefabs"));
        builder->setModel(
            model == "tiles"    ? DungeonModel::Tiles
            : model == "caves"  ? DungeonModel::Caves
            : model == "free"   ? DungeonModel::Free
            : model == "pieces" ? DungeonModel::Pieces
            : model == "learned" ? DungeonModel::Learned
                                : DungeonModel::Prefabs);
    }
    builder->setSampleName(json.value("sample", "Sample"));
    if (json.contains("walkable") && json["walkable"].is_array())
    {
        std::vector<int> walkable;
        for (const auto& tile : json["walkable"])
        {
            if (tile.is_number_integer())
            {
                walkable.push_back(tile.get<int>());
            }
        }
        builder->setWalkableTiles(std::move(walkable));
    }
    if (json.contains("pieceGrid") && json["pieceGrid"].is_array() && json["pieceGrid"].size() >= 2 &&
        json["pieceGrid"][0].is_number_integer() && json["pieceGrid"][1].is_number_integer())
    {
        builder->setPieceGrid(json["pieceGrid"][0].get<int>(), json["pieceGrid"][1].get<int>());
    }
    builder->setEdgePrefix(json.value("edgePrefix", "Edge"));
    builder->setBorderEdge(json.value("borderEdge", ""));
    builder->setEmptyWeight(json.value("emptyWeight", 1.f));
    builder->setCaveFill(json.value("caveFill", builder->caveFill()));
    builder->setCaveSmooth(json.value("caveSmooth", builder->caveSmooth()));
    if (json.contains("grid") && json["grid"].is_array() && json["grid"].size() >= 2 &&
        json["grid"][0].is_number_integer() && json["grid"][1].is_number_integer())
    {
        builder->setGridSize(json["grid"][0].get<int>(), json["grid"][1].get<int>());
    }
    if (json.contains("roomSize") && json["roomSize"].is_array() && json["roomSize"].size() >= 2 &&
        json["roomSize"][0].is_number_integer() && json["roomSize"][1].is_number_integer())
    {
        builder->setRoomSize(json["roomSize"][0].get<int>(), json["roomSize"][1].get<int>());
    }
    builder->setCorridorWidth(json.value("corridorWidth", builder->corridorWidth()));
    builder->setLoops(json.value("loops", builder->loops()));
    builder->setFloorTile(json.value("floorTile", builder->floorTile()));
    builder->setWallTile(json.value("wallTile", builder->wallTile()));
    builder->setWallColliders(json.value("wallColliders", true));
    builder->setWallThickness(json.value("wallThickness", builder->wallThickness()));
    std::vector<DungeonRoomEntry> rooms;
    if (json.contains("rooms") && json["rooms"].is_array())
    {
        for (const auto& entry : json["rooms"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            DungeonRoomEntry room;
            room.prefab = entry.value("prefab", "");
            room.width = entry.value("width", 1);
            room.depth = entry.value("depth", 1);
            room.weight = entry.value("weight", 1.f);
            rooms.push_back(std::move(room));
        }
    }
    builder->setRooms(std::move(rooms));
    std::vector<DungeonSpawnRule> spawns;
    if (json.contains("spawns") && json["spawns"].is_array())
    {
        for (const auto& entry : json["spawns"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            DungeonSpawnRule rule;
            rule.prefab = entry.value("prefab", "");
            rule.point = entry.value("point", "Spawn");
            const std::string where = toLower(entry.value("where", "any"));
            rule.where = where == "start"      ? DungeonSpawnWhere::Start
                         : where == "end"      ? DungeonSpawnWhere::End
                         : where == "between"  ? DungeonSpawnWhere::Between
                         : where == "notstart" ? DungeonSpawnWhere::NotStart
                                               : DungeonSpawnWhere::Any;
            rule.minSteps = entry.value("minSteps", 0);
            rule.maxSteps = entry.value("maxSteps", -1);
            rule.chance = entry.value("chance", 1.f);
            rule.chanceFar = entry.value("chanceFar", -1.f);
            rule.weight = entry.value("weight", 1.f);
            rule.maxCount = entry.value("max", 0);
            rule.perRoom = entry.value("perRoom", 0);
            rule.minZone = entry.value("minZone", 0);
            rule.maxZone = entry.value("maxZone", -1);
            rule.countMin = entry.value("countMin", 1);
            rule.countMax = entry.value("countMax", rule.countMin);
            rule.spread = entry.value("spread", 1.f);
            rule.apart = entry.value("apart", 0.f);
            rule.cost = entry.value("cost", 0.f);
            spawns.push_back(std::move(rule));
        }
    }
    builder->setSpawns(std::move(spawns));
    builder->setSpawnEvery(json.value("spawnEvery", builder->spawnEvery()));
    builder->setSpawnBudget(json.value("spawnBudget", 0.f), json.value("spawnBudgetFar", -1.f));
    std::vector<DungeonLockEntry> locks;
    if (json.contains("locks") && json["locks"].is_array())
    {
        for (const auto& entry : json["locks"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            DungeonLockEntry lock;
            lock.key = entry.value("key", "");
            lock.door = entry.value("door", "");
            lock.point = entry.value("point", "Spawn Key");
            locks.push_back(std::move(lock));
        }
    }
    builder->setLocks(std::move(locks));
    // The plan of what was built in the editor, so a game that does not generate at
    // its start can still ask which room is which.
    if (json.contains("plan") && json["plan"].is_object())
    {
        const auto& saved = json["plan"];
        DungeonPlan plan;
        plan.seed = saved.value("seed", 0u);
        plan.complete = saved.value("complete", false);
        const auto numbers = [](const nlohmann::json& row, std::size_t count) {
            if (!row.is_array() || row.size() < count)
            {
                return false;
            }
            for (std::size_t i = 0; i < count; ++i)
            {
                if (!row[i].is_number_integer())
                {
                    return false;
                }
            }
            return true;
        };
        if (saved.contains("rooms") && saved["rooms"].is_array())
        {
            for (const auto& row : saved["rooms"])
            {
                if (!numbers(row, 8))
                {
                    continue;
                }
                DungeonRoom room;
                room.shape = row[0].get<int>();
                room.x = row[1].get<int>();
                room.z = row[2].get<int>();
                room.turns = row[3].get<int>() & 3;
                room.width = std::max(1, row[4].get<int>());
                room.depth = std::max(1, row[5].get<int>());
                const int role = row[6].get<int>();
                room.role = role == 1 ? DungeonRole::Start : (role == 2 ? DungeonRole::End : DungeonRole::Room);
                room.steps = row[7].get<int>();
                room.zone = row.size() > 8 && row[8].is_number_integer() ? std::max(0, row[8].get<int>()) : 0;
                room.floor = row.size() > 9 && row[9].is_number_integer() ? std::max(0, row[9].get<int>()) : 0;
                plan.rooms.push_back(std::move(room));
            }
        }
        const int roomCount = static_cast<int>(plan.rooms.size());
        if (saved.contains("links") && saved["links"].is_array())
        {
            for (const auto& row : saved["links"])
            {
                if (!numbers(row, 2))
                {
                    continue;
                }
                const int a = row[0].get<int>();
                const int b = row[1].get<int>();
                if (a >= 0 && b >= 0 && a < roomCount && b < roomCount && a != b)
                {
                    plan.rooms[static_cast<std::size_t>(a)].links.push_back(b);
                    plan.rooms[static_cast<std::size_t>(b)].links.push_back(a);
                }
            }
        }
        if (saved.contains("caps") && saved["caps"].is_array())
        {
            for (const auto& row : saved["caps"])
            {
                if (numbers(row, 3))
                {
                    const int kind = row.size() > 3 && row[3].is_number_integer() ? std::max(0, row[3].get<int>()) : 0;
                    const int floor = row.size() > 4 && row[4].is_number_integer() ? std::max(0, row[4].get<int>()) : 0;
                    plan.caps.push_back({row[0].get<int>(), row[1].get<int>(), static_cast<DungeonSide>(row[2].get<int>() & 3), kind, floor});
                }
            }
        }
        const auto roomIn = [roomCount](int room) { return room >= 0 && room < roomCount; };
        if (saved.contains("doorways") && saved["doorways"].is_array())
        {
            for (const auto& row : saved["doorways"])
            {
                if (numbers(row, 5) && roomIn(row[0].get<int>()) && roomIn(row[1].get<int>()))
                {
                    const int kind = row.size() > 5 && row[5].is_number_integer() ? std::max(0, row[5].get<int>()) : 0;
                    plan.doorways.push_back(
                        {row[0].get<int>(), row[1].get<int>(), row[2].get<int>(), row[3].get<int>(),
                         static_cast<DungeonSide>(row[4].get<int>() & 3), kind,
                         row.size() > 6 && row[6].is_number_integer() ? std::max(0, row[6].get<int>()) : 0});
                }
            }
        }
        // The Free model: where each room, cap and doorway is, row for row with them.
        if (saved.contains("places") && saved["places"].is_object())
        {
            const nlohmann::json& places = saved["places"];
            const auto rowsOf = [&](const char* key) -> const nlohmann::json* {
                return places.contains(key) && places[key].is_array() ? &places[key] : nullptr;
            };
            const auto real = [](const nlohmann::json& row, std::size_t count) {
                if (!row.is_array() || row.size() < count)
                {
                    return false;
                }
                for (std::size_t i = 0; i < count; ++i)
                {
                    if (!row[i].is_number())
                    {
                        return false;
                    }
                }
                return true;
            };
            if (const nlohmann::json* rows = rowsOf("rooms"))
            {
                for (std::size_t i = 0; i < rows->size() && i < plan.rooms.size(); ++i)
                {
                    if (real((*rows)[i], 5))
                    {
                        DungeonRoom& room = plan.rooms[i];
                        room.free = true;
                        room.px = (*rows)[i][0].get<float>();
                        room.pz = (*rows)[i][1].get<float>();
                        room.yaw = (*rows)[i][2].get<float>();
                        room.halfX = (*rows)[i][3].get<float>();
                        room.halfZ = (*rows)[i][4].get<float>();
                    }
                }
            }
            if (const nlohmann::json* rows = rowsOf("caps"))
            {
                for (std::size_t i = 0; i < rows->size() && i < plan.caps.size(); ++i)
                {
                    if (real((*rows)[i], 3))
                    {
                        plan.caps[i].free = true;
                        plan.caps[i].px = (*rows)[i][0].get<float>();
                        plan.caps[i].pz = (*rows)[i][1].get<float>();
                        plan.caps[i].yaw = (*rows)[i][2].get<float>();
                    }
                }
            }
            if (const nlohmann::json* rows = rowsOf("doorways"))
            {
                for (std::size_t i = 0; i < rows->size() && i < plan.doorways.size(); ++i)
                {
                    if (real((*rows)[i], 3))
                    {
                        plan.doorways[i].free = true;
                        plan.doorways[i].px = (*rows)[i][0].get<float>();
                        plan.doorways[i].pz = (*rows)[i][1].get<float>();
                        plan.doorways[i].yaw = (*rows)[i][2].get<float>();
                    }
                }
            }
        }
        if (saved.contains("locks") && saved["locks"].is_array())
        {
            for (const auto& row : saved["locks"])
            {
                if (numbers(row, 3) && roomIn(row[0].get<int>()) && roomIn(row[1].get<int>()))
                {
                    plan.locks.push_back({row[0].get<int>(), row[1].get<int>(), row[2].get<int>()});
                }
            }
        }
        if (saved.contains("keys") && saved["keys"].is_array())
        {
            for (const auto& room : saved["keys"])
            {
                if (room.is_number_integer() && roomIn(room.get<int>()))
                {
                    plan.keyRooms.push_back(room.get<int>());
                }
            }
        }
        builder->setPlan(std::move(plan));
    }
    node.attach(std::move(builder));
    return true;
}

MH_SCENE_NOINLINE bool loadVideoPlayerObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto player = std::make_unique<VideoPlayer>();
    player->setClip(json.value("clip", ""));
    player->setLoop(json.value("loop", true));
    player->setPlayOnLoad(json.value("playOnLoad", true));
    player->setVolume(json.value("volume", 1.f));
    player->setMuted(json.value("muted", false));
    player->setBus(toLower(json.value("bus", "sfx")) == "music" ? audio::Bus::Music : audio::Bus::Sfx);
    player->setMaterialSlot(json.value("materialSlot", -1));
    node.attach(std::move(player));
    return true;
}

MH_SCENE_NOINLINE bool loadCameraScreenObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto screen = std::make_unique<CameraScreen>();
    const auto whole = [&json](const char* key, int fallback) {
        return json.contains(key) && json[key].is_number() ? static_cast<int>(json[key].get<double>()) : fallback;
    };
    screen->setCamera(json.contains("camera") && json["camera"].is_string() ? json["camera"].get<std::string>() : std::string());
    screen->setSize(whole("width", screen->width()), whole("height", screen->height()));
    screen->setEvery(whole("every", screen->every()));
    screen->setWhenVisible(!(json.contains("whenVisible") && json["whenVisible"].is_boolean() && !json["whenVisible"].get<bool>()));
    screen->setMaterialSlot(whole("materialSlot", -1));
    node.attach(std::move(screen));
    return true;
}

MH_SCENE_NOINLINE bool loadPuppetObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto puppet = std::make_unique<Puppet>();
    puppet->setFile(json.value("file", ""));
    puppet->setPixelsPerUnit(json.value("pixelsPerUnit", 0.f));
    vector3 color;
    if (readVec3(json, "color", color))
    {
        puppet->setColor(color);
    }
    puppet->setOpacity(json.value("opacity", 1.f));
    puppet->setFlipX(json.value("flipX", false));
    puppet->setSortingOrder(json.value("sortingOrder", 0));
    puppet->setLit(json.value("lit", false));
    vector3 wrap;
    if (readVec3(json, "wrap", wrap))
    {
        puppet->setWrap(wrap);
    }
    node.attach(std::move(puppet));
    return true;
}

MH_SCENE_NOINLINE bool loadExpressionRigObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto rig = std::make_unique<ExpressionRig>();
    const auto parameters = json.find("parameters");
    if (parameters != json.end() && parameters->is_array())
    {
        for (const auto& entry : *parameters)
        {
            if (!entry.is_object())
            {
                continue;
            }
            const std::string name = entry.value("name", "");
            const float minimum = entry.value("min", 0.f);
            const float maximum = entry.value("max", 1.f);
            const float rest = entry.value("rest", 0.f);
            if (rig->addParameter(name, minimum, maximum, rest) >= 0)
            {
                rig->setParameter(name, entry.value("value", rest));
            }
        }
    }
    std::vector<Expression> expressions;
    const auto list = json.find("expressions");
    if (list != json.end() && list->is_array())
    {
        for (const auto& item : *list)
        {
            if (!item.is_object())
            {
                continue;
            }
            Expression expression;
            expression.name = item.value("name", "");
            const auto entries = item.find("entries");
            if (expression.name.empty() || entries == item.end() || !entries->is_array())
            {
                continue;
            }
            for (const auto& entry : *entries)
            {
                if (!entry.is_object())
                {
                    continue;
                }
                ExpressionEntry made;
                made.parameter = entry.value("parameter", "");
                made.value = entry.value("value", 0.f);
                const std::string mode = entry.value("mode", "set");
                made.mode = mode == "add" ? ExpressionMode::Add : (mode == "multiply" ? ExpressionMode::Multiply : ExpressionMode::Set);
                if (!made.parameter.empty())
                {
                    expression.entries.push_back(made);
                }
            }
            expressions.push_back(std::move(expression));
        }
    }
    rig->setExpressions(std::move(expressions));
    if (const auto life = json.find("life"); life != json.end() && life->is_object())
    {
        std::string lifeError;
        if (!rig->setLifeJson(life->dump(), lifeError))
        {
            logError("Scene: an expression rig's life was left out: %s", lifeError.c_str());
        }
    }
    if (const auto deformers = json.find("deformers"); deformers != json.end() && deformers->is_array())
    {
        std::string deformersError;
        if (!rig->setDeformersJson(deformers->dump(), deformersError))
        {
            logError("Scene: an expression rig's deformers were left out: %s", deformersError.c_str());
        }
    }
    // The face the scene starts with is there at once, with no fade.
    rig->setExpression(json.value("expression", ""), 0.f);
    node.attach(std::move(rig));
    return true;
}

MH_SCENE_NOINLINE bool loadLiquidSurfaceObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto water = std::make_unique<LiquidSurface>();
    water->setExtents(json.value("halfX", water->halfX()), json.value("halfZ", water->halfZ()));
    water->setCellSize(json.value("cellSize", water->cellSize()));
    water->setWaveSpeed(json.value("waveSpeed", water->waveSpeed()));
    water->setDamping(json.value("damping", water->damping()));
    water->setMaxWave(json.value("maxWave", water->maxWave()));
    water->setPush(json.value("push", water->push()));
    vector3 value;
    if (readVec3(json, "color", value))
    {
        water->setColor(value);
    }
    water->setOpacity(json.value("opacity", water->opacity()));
    water->setRefraction(json.value("refraction", water->refraction()));
    water->setWaveRefraction(json.value("waveRefraction", water->waveRefraction()));
    water->setReflection(json.value("reflection", 0.f));
    water->setLocalLights(json.value("localLights", false));
    water->setBuoyancy(json.value("buoyancy", water->buoyancy()));
    water->setDensity(json.value("density", water->density()));
    water->setDrag(json.value("drag", water->drag()));
    node.attach(std::move(water));
    return true;
}

MH_SCENE_NOINLINE bool loadLiquidVolumeObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto liquid = std::make_unique<LiquidVolume>();
    vector3 value;
    if (readVec3(json, "extents", value))
    {
        liquid->setExtents(value);
    }
    liquid->setCellSize(json.value("cellSize", liquid->cellSize()));
    liquid->setCapacity(json.value("capacity", liquid->capacity()));
    liquid->setStiffness(json.value("stiffness", liquid->stiffness()));
    liquid->setRestDensity(json.value("restDensity", liquid->restDensity()));
    liquid->setViscosity(json.value("viscosity", liquid->viscosity()));
    liquid->setGravityScale(json.value("gravityScale", liquid->gravityScale()));
    liquid->setSpread(json.value("spread", 0.f));
    liquid->setGranular(json.value("granular", false));
    liquid->setFrictionAngle(json.value("frictionAngle", liquid->frictionAngle()));
    liquid->setCohesion(json.value("cohesion", liquid->cohesion()));
    liquid->setCastShadows(json.value("castShadows", false));
    liquid->setMaterialId(json.value("material", ""));
    if (readVec3(json, "color", value))
    {
        liquid->setColor(value);
    }
    liquid->setOpacity(json.value("opacity", liquid->opacity()));
    liquid->setRefraction(json.value("refraction", liquid->refraction()));
    liquid->setWaveRefraction(json.value("waveRefraction", liquid->waveRefraction()));
    liquid->setReflection(json.value("reflection", 0.f));
    liquid->setLocalLights(json.value("localLights", false));
    liquid->setSurfaceLevel(json.value("surfaceLevel", liquid->surfaceLevel()));
    liquid->setDrawParticles(json.value("drawParticles", liquid->drawParticles()));
    liquid->setBuoyancy(json.value("buoyancy", liquid->buoyancy()));
    liquid->setDensity(json.value("density", liquid->density()));
    liquid->setDrag(json.value("drag", liquid->drag()));
    std::vector<LiquidFill> fills;
    const auto fillList = json.find("fill");
    if (fillList != json.end() && fillList->is_array())
    {
        for (const auto& entry : *fillList)
        {
            if (!entry.is_object())
            {
                continue;
            }
            LiquidFill block;
            readVec3(entry, "center", block.center);
            readVec3(entry, "halfSize", block.halfSize);
            fills.push_back(block);
        }
    }
    liquid->setInitialFills(std::move(fills));
    node.attach(std::move(liquid));
    return true;
}

MH_SCENE_NOINLINE bool loadLiquidEmitterObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto emitter = std::make_unique<LiquidEmitter>();
    emitter->setRate(json.value("rate", emitter->rate()));
    vector3 value;
    if (readVec3(json, "halfSize", value))
    {
        emitter->setHalfSize(value);
    }
    if (readVec3(json, "velocity", value))
    {
        emitter->setVelocity(value);
    }
    emitter->setDrain(json.value("drain", emitter->drain()));
    emitter->setRadius(json.value("radius", emitter->radius()));
    emitter->setActive(json.value("active", emitter->active()));
    node.attach(std::move(emitter));
    return true;
}

MH_SCENE_NOINLINE bool loadSwarmSpawnerObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto spawner = std::make_unique<SwarmSpawner>();
    spawner->setRate(json.value("rate", spawner->rate()));
    vector3 halfSize;
    if (readVec3(json, "halfSize", halfSize))
    {
        spawner->setHalfSize(halfSize);
    }
    spawner->setLimit(json.value("limit", spawner->limit()));
    spawner->setActive(json.value("active", spawner->active()));
    node.attach(std::move(spawner));
    return true;
}

MH_SCENE_NOINLINE bool loadSpringBonesObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto springs = std::make_unique<SpringBones>();
    springs->setStiffness(json.value("stiffness", springs->stiffness()));
    springs->setDrag(json.value("drag", springs->drag()));
    vector3 force;
    if (readVec3(json, "force", force))
    {
        springs->setForce(force);
    }
    springs->setRadius(json.value("radius", springs->radius()));
    springs->setWeight(json.value("weight", springs->weight()));
    std::vector<SpringBoneEntry> bones;
    if (json.contains("bones") && json["bones"].is_array())
    {
        for (const auto& item : json["bones"])
        {
            SpringBoneEntry entry;
            if (item.is_string())
            {
                entry.bone = item.get<std::string>();
            }
            else if (item.is_object())
            {
                entry.bone = item.value("bone", "");
                entry.chain = item.value("chain", true);
                entry.stiffness = item.value("stiffness", -1.f);
                entry.drag = item.value("drag", -1.f);
                entry.radius = item.value("radius", -1.f);
                entry.forceScale = item.value("forceScale", 1.f);
            }
            if (!entry.bone.empty())
            {
                bones.push_back(std::move(entry));
            }
        }
    }
    springs->setBones(std::move(bones));
    std::vector<SpringBoneCollider> colliders;
    if (json.contains("colliders") && json["colliders"].is_array())
    {
        for (const auto& item : json["colliders"])
        {
            if (!item.is_object())
            {
                continue;
            }
            SpringBoneCollider collider;
            collider.bone = item.value("bone", "");
            readVec3(item, "offset", collider.offset);
            collider.radius = item.value("radius", collider.radius);
            if (!collider.bone.empty())
            {
                colliders.push_back(std::move(collider));
            }
        }
    }
    springs->setColliders(std::move(colliders));
    node.attach(std::move(springs));
    return true;
}

MH_SCENE_NOINLINE bool loadTailAnimatorObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto tail = std::make_unique<TailAnimator>();
    // A value of the wrong kind is passed over; the others are taken.
    TailAnimatorSettings settings;
    readTailAnimatorSettings(json, settings);
    tail->setSettings(settings);
    std::vector<TailChain> chains;
    if (json.contains("chains"))
    {
        readTailChains(json["chains"], chains);
    }
    tail->setChains(std::move(chains));
    std::vector<TailCollider> colliders;
    if (json.contains("colliders"))
    {
        readTailColliders(json["colliders"], colliders);
    }
    tail->setColliders(std::move(colliders));
    node.attach(std::move(tail));
    return true;
}

MH_SCENE_NOINLINE bool loadWindObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto wind = std::make_unique<Wind>();
    WindSettings settings;
    readWindSettings(json, settings);
    wind->setSettings(settings);
    node.attach(std::move(wind));
    return true;
}

MH_SCENE_NOINLINE bool loadRagdollObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto ragdoll = std::make_unique<Ragdoll>();
    ragdoll->setMass(json.value("mass", ragdoll->mass()));
    ragdoll->setFriction(json.value("friction", ragdoll->friction()));
    ragdoll->setLayer(json.value("layer", ragdoll->layer()));
    ragdoll->setSelfCollide(json.value("selfCollide", ragdoll->selfCollide()));
    ragdoll->setBlendTime(json.value("blendTime", ragdoll->blendTime()));
    std::vector<RagdollBone> bones;
    if (json.contains("bones") && json["bones"].is_array())
    {
        for (const auto& item : json["bones"])
        {
            if (!item.is_object())
            {
                continue;
            }
            RagdollBone bone;
            bone.bone = item.value("bone", "");
            bone.radius = item.value("radius", bone.radius);
            bone.swing = item.value("swing", bone.swing);
            bone.twist = item.value("twist", bone.twist);
            bone.hinge = item.value("hinge", false);
            if (bone.hinge)
            {
                vector3 axis;
                if (readVec3(item, "axis", axis))
                {
                    bone.hingeAxis = axis;
                }
                bone.hingeMin = item.value("min", bone.hingeMin);
                bone.hingeMax = item.value("max", bone.hingeMax);
            }
            if (!bone.bone.empty())
            {
                bones.push_back(std::move(bone));
            }
        }
    }
    ragdoll->setBones(std::move(bones));
    ragdoll->setActive(json.value("active", false));
    node.attach(std::move(ragdoll));
    return true;
}

MH_SCENE_NOINLINE bool loadJointObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto joint = std::make_unique<Joint>();
    Joint::Kind kind = joint->kind();
    if (json.contains("kind") && json["kind"].is_string() &&
        !Joint::kindFromName(toLower(json["kind"].get<std::string>()).c_str(), kind))
    {
        logError("Joint: unknown kind '%s'; keeping hinge", json["kind"].get<std::string>().c_str());
    }
    joint->setKind(kind);
    joint->setOther(json.value("other", ""));
    vector3 value;
    if (readVec3(json, "anchor", value))
    {
        joint->setAnchor(value);
    }
    if (readVec3(json, "otherAnchor", value))
    {
        joint->setOtherAnchor(value);
    }
    if (readVec3(json, "axis", value))
    {
        joint->setAxis(value);
    }
    joint->setLimits(json.value("limits", joint->limits()));
    joint->setLimitMin(json.value("limitMin", joint->limitMin()));
    joint->setLimitMax(json.value("limitMax", joint->limitMax()));
    joint->setSwing(json.value("swing", joint->swing()));
    joint->setSpringFrequency(json.value("springFrequency", joint->springFrequency()));
    joint->setSpringDamping(json.value("springDamping", joint->springDamping()));
    joint->setFriction(json.value("friction", joint->friction()));
    Joint::Motor motor = joint->motor();
    if (json.contains("motor") && json["motor"].is_string() &&
        !Joint::motorFromName(toLower(json["motor"].get<std::string>()).c_str(), motor))
    {
        logError("Joint: unknown motor '%s'; keeping off", json["motor"].get<std::string>().c_str());
    }
    joint->setMotor(motor);
    joint->setMotorTarget(json.value("motorTarget", joint->motorTarget()));
    joint->setMotorForce(json.value("motorForce", joint->motorForce()));
    joint->setCollide(json.value("collide", joint->collide()));
    joint->setBreakForce(json.value("breakForce", joint->breakForce()));
    node.attach(std::move(joint));
    return true;
}

MH_SCENE_NOINLINE bool loadVehicleObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto vehicle = std::make_unique<Vehicle>();
    vehicle->setMaxTorque(json.value("maxTorque", vehicle->maxTorque()));
    vehicle->setMinRpm(json.value("minRpm", vehicle->minRpm()));
    vehicle->setMaxRpm(json.value("maxRpm", vehicle->maxRpm()));
    vehicle->setAutomatic(json.value("automatic", vehicle->automatic()));
    if (json.contains("gearRatios") && json["gearRatios"].is_array())
    {
        std::vector<float> ratios;
        for (const auto& ratio : json["gearRatios"])
        {
            if (ratio.is_number())
            {
                ratios.push_back(ratio.get<float>());
            }
        }
        vehicle->setGearRatios(std::move(ratios));
    }
    vehicle->setReverseRatio(json.value("reverseRatio", vehicle->reverseRatio()));
    vehicle->setShiftUpRpm(json.value("shiftUpRpm", vehicle->shiftUpRpm()));
    vehicle->setShiftDownRpm(json.value("shiftDownRpm", vehicle->shiftDownRpm()));
    vehicle->setDifferentialRatio(json.value("differentialRatio", vehicle->differentialRatio()));
    vehicle->setLimitedSlip(json.value("limitedSlip", vehicle->limitedSlip()));
    vehicle->setAntiRoll(json.value("antiRoll", vehicle->antiRoll()));
    vehicle->setMaxTilt(json.value("maxTilt", vehicle->maxTilt()));
    vector3 value;
    if (readVec3(json, "centerOfMass", value))
    {
        vehicle->setCenterOfMass(value);
    }
    if (const auto keep = json.find("keepInertia"); keep != json.end() && keep->is_boolean())
    {
        vehicle->setKeepInertia(keep->get<bool>());
    }
    Vehicle::WheelCast cast = vehicle->wheelCast();
    if (json.contains("wheelCast") && json["wheelCast"].is_string() &&
        !Vehicle::wheelCastFromName(toLower(json["wheelCast"].get<std::string>()).c_str(), cast))
    {
        logError("Vehicle: unknown wheelCast '%s'; keeping cylinder", json["wheelCast"].get<std::string>().c_str());
    }
    vehicle->setWheelCast(cast);
    std::vector<VehicleWheel> wheels;
    if (json.contains("wheels") && json["wheels"].is_array())
    {
        for (const auto& item : json["wheels"])
        {
            if (!item.is_object())
            {
                continue;
            }
            VehicleWheel wheel;
            wheel.node = item.value("node", "");
            readVec3(item, "position", wheel.position);
            wheel.radius = item.value("radius", wheel.radius);
            wheel.width = item.value("width", wheel.width);
            wheel.suspensionUp = item.value("suspensionUp", wheel.suspensionUp);
            wheel.suspensionDown = item.value("suspensionDown", wheel.suspensionDown);
            wheel.springFrequency = item.value("springFrequency", wheel.springFrequency);
            wheel.springDamping = item.value("springDamping", wheel.springDamping);
            wheel.steer = item.value("steer", wheel.steer);
            wheel.driven = item.value("driven", wheel.driven);
            wheel.brakeTorque = item.value("brakeTorque", wheel.brakeTorque);
            wheel.handBrakeTorque = item.value("handBrakeTorque", wheel.handBrakeTorque);
            wheel.grip = item.value("grip", wheel.grip);
            wheels.push_back(std::move(wheel));
        }
    }
    vehicle->setWheels(std::move(wheels));
    node.attach(std::move(vehicle));
    return true;
}

MH_SCENE_NOINLINE bool loadRopeObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto rope = std::make_unique<Rope>();
    rope->setLength(json.value("length", rope->length()));
    rope->setSegments(json.value("segments", rope->segments()));
    rope->setRadius(json.value("radius", rope->radius()));
    rope->setSides(json.value("sides", rope->sides()));
    Rope::End end = rope->end();
    if (json.contains("end") && json["end"].is_string() &&
        !Rope::endFromName(toLower(json["end"].get<std::string>()).c_str(), end))
    {
        logError("Rope: unknown end '%s'; keeping free", json["end"].get<std::string>().c_str());
    }
    rope->setEnd(end);
    vector3 value;
    if (readVec3(json, "endPoint", value))
    {
        rope->setEndPoint(value);
    }
    rope->setEndNode(json.value("endNode", ""));
    rope->setStiffness(json.value("stiffness", rope->stiffness()));
    rope->setDamping(json.value("damping", rope->damping()));
    rope->setGravityScale(json.value("gravityScale", rope->gravityScale()));
    rope->setFriction(json.value("friction", rope->friction()));
    rope->setIterations(json.value("iterations", rope->iterations()));
    rope->setLayer(json.value("layer", rope->layer()));
    if (readVec3(json, "wind", value))
    {
        rope->setWind(value);
    }
    rope->setWindDrag(json.value("windDrag", rope->windDrag()));
    rope->setGust(json.value("gust", rope->gust()));
    rope->setMaterialId(json.value("material", ""));
    node.attach(std::move(rope));
    return true;
}

MH_SCENE_NOINLINE bool loadReactiveFogObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto fog = std::make_unique<ReactiveFog>();
    vector3 value;
    if (readVec3(json, "extents", value))
    {
        fog->setExtents(value);
    }
    fog->setFogHeight(json.value("fogHeight", fog->fogHeight()));
    fog->setResolution(json.value("resolution", fog->resolution()));
    fog->setLayerCount(json.value("layerCount", fog->layerCount()));
    if (readVec3(json, "color", value))
    {
        fog->setColor(value);
    }
    fog->setDensity(json.value("density", fog->density()));
    fog->setRefillRate(json.value("refillRate", fog->refillRate()));
    fog->setPushStrength(json.value("pushStrength", fog->pushStrength()));
    fog->setSwirl(json.value("swirl", fog->swirl()));
    fog->setDamping(json.value("damping", fog->damping()));
    fog->setNoiseScale(json.value("noiseScale", fog->noiseScale()));
    fog->setNoiseSpeed(json.value("noiseSpeed", fog->noiseSpeed()));
    fog->setEdgeFade(json.value("edgeFade", fog->edgeFade()));
    fog->setAutoPushers(json.value("autoPushers", fog->autoPushers()));
    node.attach(std::move(fog));
    return true;
}

MH_SCENE_NOINLINE bool loadLineObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto line = std::make_unique<LineRenderer>();
    line->setLoop(json.value("loop", false));
    line->setUseWorldSpace(json.value("useWorldSpace", false));
    line->setStartWidth(json.value("startWidth", line->startWidth()));
    line->setEndWidth(json.value("endWidth", line->endWidth()));
    vector3 rgb;
    float alpha = 1.f;
    if (readVec3(json, "startColor", rgb))
    {
        if (json["startColor"].is_array() && json["startColor"].size() >= 4)
        {
            alpha = json["startColor"][3].get<float>();
        }
        line->setStartColor(rgb, alpha);
    }
    alpha = 1.f;
    if (readVec3(json, "endColor", rgb))
    {
        if (json["endColor"].is_array() && json["endColor"].size() >= 4)
        {
            alpha = json["endColor"][3].get<float>();
        }
        line->setEndColor(rgb, alpha);
    }
    if (json.contains("positions") && json["positions"].is_array())
    {
        std::vector<vector3> positions;
        positions.reserve(json["positions"].size());
        for (const auto& entry : json["positions"])
        {
            if (!entry.is_array() || entry.size() < 3)
            {
                continue;
            }
            positions.push_back({
                entry[0].get<float>(),
                entry[1].get<float>(),
                entry[2].get<float>()});
        }
        if (!positions.empty())
        {
            line->setPositions(std::move(positions));
        }
    }
    node.attach(std::move(line));
    return true;
}

MH_SCENE_NOINLINE bool loadAnimatorObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto animator = std::make_unique<Animator>();
    animator->setClip(json.value("clip", std::string{}));
    animator->setLoop(json.value("loop", true));
    animator->setSpeed(json.value("speed", 1.f));
    if (json.contains("time"))
    {
        animator->setTime(json.value("time", 0.f));
    }
    animator->setPlaying(json.value("playing", true));
    animator->setAlwaysAnimate(json.value("alwaysAnimate", false));
    node.attach(std::move(animator));
    return true;
}

MH_SCENE_NOINLINE bool loadSoundObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    (void)catalog;
    (void)untexturedMaterial;
    auto sound = std::make_unique<Sound>();
    sound->setClip(json.value("clip", sound->clip()));
    if (json.contains("clips") && json["clips"].is_array())
    {
        std::vector<std::string> clips;
        for (const nlohmann::json& item : json["clips"])
        {
            if (item.is_string())
            {
                clips.push_back(item.get<std::string>());
            }
        }
        sound->setClips(std::move(clips));
    }
    sound->setPlayOnLoad(json.value("playOnLoad", true));
    sound->setLoop(json.value("loop", sound->loop()));
    sound->setVolume(json.value("volume", sound->volume()));
    sound->setPitch(json.value("pitch", sound->pitch()));
    sound->setMute(json.value("mute", false));
    sound->setSpatial(json.value("spatial", true));
    const std::string busName = toLower(json.value("bus", "sfx"));
    if (busName == "music")
    {
        sound->setBus(audio::Bus::Music);
    }
    else if (busName == "master")
    {
        sound->setBus(audio::Bus::Master);
    }
    else
    {
        sound->setBus(audio::Bus::Sfx);
    }
    sound->setRefDistance(json.value("refDistance", sound->refDistance()));
    sound->setMaxDistance(json.value("maxDistance", sound->maxDistance()));
    const bool playing = json.value("playing", true);
    // Flag only before attach (setPlaying does not AL-play until node() is set).
    // onAttached defers play until first update after world pose sync.
    sound->setPlaying(playing);
    node.attach(std::move(sound));
    return true;
}

MH_SCENE_NOINLINE bool loadTerrainObject(
    const nlohmann::json& json, Node& node, float aspect, const AssetCatalog& catalog, Material* untexturedMaterial)
{
    (void)aspect;
    auto terrain = std::make_unique<Terrain>();
    terrain->setResolution(json.value("resolution", json.value("heightmapResolution", Terrain::kDefaultResolution)));
    terrain->setMapSize(json.value("mapSize", json.value("worldSize", Terrain::kDefaultMapSize)));
    terrain->setMaxHeight(json.value("maxHeight", json.value("heightScale", Terrain::kDefaultMaxHeight)));
    terrain->setSeed(json.value("seed", Terrain::kDefaultSeed));
    if (json.contains("noiseScale"))
    {
        terrain->setNoiseScale(json.value("noiseScale", Terrain::kDefaultNoiseScale));
    }
    else if (json.contains("frequency"))
    {
        // frequency is world-space; approximate noiseScale across the map.
        const float frequency = json.value("frequency", 0.05f);
        const float mapSize = std::max(terrain->mapSize(), 0.01f);
        terrain->setNoiseScale(std::max(frequency, 0.0001f) * mapSize);
    }
    terrain->setOctaves(json.value("octaves", Terrain::kDefaultOctaves));
    terrain->setLacunarity(json.value("lacunarity", Terrain::kDefaultLacunarity));
    terrain->setGain(json.value("gain", Terrain::kDefaultGain));
    terrain->setUvTiles(json.value("uvTiles", Terrain::kDefaultUvTiles));
    terrain->setWorldTiling(json.value("worldTiling", Terrain::kDefaultWorldTiling));
    terrain->setHeightDirtStart(json.value("heightDirtStart", Terrain::kDefaultHeightDirtStart));
    terrain->setHeightRockStart(json.value("heightRockStart", Terrain::kDefaultHeightRockStart));
    terrain->setHeightSnowStart(json.value("heightSnowStart", Terrain::kDefaultHeightSnowStart));
    terrain->setSlopeStart(json.value("slopeStart", Terrain::kDefaultSlopeStart));
    terrain->setSlopeFull(json.value("slopeFull", Terrain::kDefaultSlopeFull));
    terrain->setTriplanarStrength(json.value("triplanarStrength", Terrain::kDefaultTriplanarStrength));
    if (json.contains("layerAlbedo") && json["layerAlbedo"].is_array())
    {
        const auto& layers = json["layerAlbedo"];
        for (int i = 0; i < Terrain::kLayerCount && i < static_cast<int>(layers.size()); ++i)
        {
            if (layers[i].is_string())
            {
                terrain->setLayerAlbedoId(i, layers[i].get<std::string>());
            }
        }
    }
    else
    {
        for (int i = 0; i < Terrain::kLayerCount; ++i)
        {
            const std::string key = "layerAlbedo" + std::to_string(i);
            if (json.contains(key) && json[key].is_string())
            {
                terrain->setLayerAlbedoId(i, json[key].get<std::string>());
            }
        }
    }
    terrain->ensureDefaultLayerIds();
    const std::string materialId = json.value("material", "");
    terrain->setMaterialId(materialId);
    if (!materialId.empty())
    {
        auto it = catalog.materials.find(materialId);
        if (it != catalog.materials.end())
        {
            terrain->setMaterial(it->second);
        }
    }
    else
    {
        // Prefer layered default over flat untextured when present in catalog.
        auto it = catalog.materials.find("terrain_layered");
        if (it != catalog.materials.end())
        {
            terrain->setMaterial(it->second);
            terrain->setMaterialId("terrain_layered");
        }
        else
        {
            terrain->setMaterial(untexturedMaterial);
        }
    }
    if (json.contains("layer"))
    {
        terrain->setLayer(json.value("layer", kLayerEnvironment));
    }
    else
    {
        terrain->setLayer(kLayerEnvironment);
    }
    // What was sculpted and painted over the generated ground, on the grid it was made on.
    if (json.contains("editResolution") && json["editResolution"].is_number_integer())
    {
        const int grid = json["editResolution"].get<int>();
        if (json.contains("sculpt") && json["sculpt"].is_string() &&
            !terrain->setSculptData(
                json["sculpt"].get<std::string>(),
                json.contains("sculptScale") && json["sculptScale"].is_number() ? json["sculptScale"].get<float>() : 0.f, grid))
        {
            logError("Terrain '%s': its sculpted heights cannot be read; the ground is the generated one", node.name().c_str());
        }
        if (json.contains("paint") && json["paint"].is_string() && !terrain->setPaintData(json["paint"].get<std::string>(), grid))
        {
            logError("Terrain '%s': its paint cannot be read; it has none", node.name().c_str());
        }
    }
    Terrain* raw = terrain.get();
    node.attach(std::move(terrain));
    raw->regenerate();
    return true;
}

// Every kind, by the name its type has in lower case (the file stores "virtualGeometry",
// "meshInstances" and so on). The loaders are reached through this table, so that no
// compiler, nor the optimizer that runs on the web player after it, puts them back together
// in one function.
struct NodeObjectLoader
{
    const char* type;
    bool (*load)(const nlohmann::json&, Node&, float, const AssetCatalog&, Material*);
};

const NodeObjectLoader kNodeObjectLoaders[] = {
    {"mesh", loadMeshObject},
    {"light", loadLightObject},
    {"camera", loadCameraObject},
    {"particles", loadParticlesObject},
    {"sprite", loadSpriteObject},
    {"tilemap", loadTilemapObject},
    {"collider", loadColliderObject},
    {"character", loadCharacterObject},
    {"softbody", loadSoftBodyObject},
    {"cloth", loadClothObject},
    {"swarm", loadSwarmObject},
    {"virtualgeometry", loadVirtualGeometryObject},
    {"meshinstances", loadMeshInstancesObject},
    {"destructible", loadDestructibleObject},
    {"navigation", loadNavigationObject},
    {"navagent", loadNavAgentObject},
    {"citybuilder", loadCityBuilderObject},
    {"dungeonbuilder", loadDungeonBuilderObject},
    {"videoplayer", loadVideoPlayerObject},
    {"camerascreen", loadCameraScreenObject},
    {"puppet", loadPuppetObject},
    {"expressionrig", loadExpressionRigObject},
    {"liquidsurface", loadLiquidSurfaceObject},
    {"liquidvolume", loadLiquidVolumeObject},
    {"liquidemitter", loadLiquidEmitterObject},
    {"swarmspawner", loadSwarmSpawnerObject},
    {"springbones", loadSpringBonesObject},
    {"tailanimator", loadTailAnimatorObject},
    {"wind", loadWindObject},
    {"ragdoll", loadRagdollObject},
    {"joint", loadJointObject},
    {"vehicle", loadVehicleObject},
    {"rope", loadRopeObject},
    {"reactivefog", loadReactiveFogObject},
    {"line", loadLineObject},
    {"animator", loadAnimatorObject},
    {"sound", loadSoundObject},
    {"terrain", loadTerrainObject},
};

bool loadNodeObject(
    const nlohmann::json& json,
    Node& node,
    float aspect,
    const AssetCatalog& catalog,
    Material* untexturedMaterial)
{
    const std::string type = toLower(json.value("type", ""));
    for (const NodeObjectLoader& loader : kNodeObjectLoaders)
    {
        if (type == loader.type)
        {
            return loader.load(json, node, aspect, catalog, untexturedMaterial);
        }
    }
    logError("Unknown node object type '%s'", json.value("type", "").c_str());
    return false;
}

Node* loadNode(
    const nlohmann::json& json,
    Node& parent,
    float aspect,
    const AssetCatalog& catalog,
    Material* untexturedMaterial,
    BehaviourSystem* behaviourSystem,
    const BehaviourCreateContext& behaviourCtx)
{
    if (!json.is_object())
    {
        logError("Scene node JSON is not an object");
        return nullptr;
    }

    auto node = std::make_unique<Node>();
    if (json.contains("name") && json["name"].is_string())
    {
        node->setName(json["name"].get<std::string>());
    }

    vector3 value;
    if (readVec3(json, "position", value))
    {
        node->setPosition(value);
    }
    if (readVec3(json, "rotation", value))
    {
        node->setEulerDegrees(value);
    }
    if (readVec3(json, "scale", value))
    {
        node->setScale(value);
    }
    if (json.contains("active") && json["active"].is_boolean() && !json["active"].get<bool>())
    {
        node->setActive(false);
    }

    // A linked instance of a prefab. A scene file keeps only its link and what differs from
    // the prefab: the node is left empty here, and the scene builds it once the file is read
    // (Scene::expandPrefabLinks). "_filled" is on the node that scene makes of the prefab.
    if (json.contains("prefab") && json["prefab"].is_string() && !json["prefab"].get<std::string>().empty())
    {
        node->setPrefabLink(json["prefab"].get<std::string>());
        if (!json.contains("_filled"))
        {
            node->setPrefabPending(true, json.contains("overrides") ? json["overrides"] : nlohmann::json::array());
            return parent.addChild(std::move(node));
        }
    }

    if (json.contains("objects") && json["objects"].is_array())
    {
        for (const auto& objectJson : json["objects"])
        {
            if (!loadNodeObject(objectJson, *node, aspect, catalog, untexturedMaterial))
            {
                return nullptr;
            }
        }
    }

    // addChild before behaviours so setScene has propagated (pending root is setScene'd
    // before load). Node dtor can then removeForNode if the pending tree is dropped.
    Node* raw = parent.addChild(std::move(node));
    if (!raw)
    {
        return nullptr;
    }

    if (json.contains("behaviours") && json["behaviours"].is_array())
    {
        for (const auto& entry : json["behaviours"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            const std::string typeId = entry.value("type", "");
            if (typeId.empty())
            {
                continue;
            }
            if (behaviourSystem && BehaviourRegistry::instance().find(typeId.c_str()))
            {
                if (behaviourSystem->hasType(raw, typeId.c_str()))
                {
                    continue;
                }
                Behaviour* created =
                    behaviourSystem->addFromRegistry(typeId.c_str(), raw, behaviourCtx, entry);
                if (!created)
                {
                    // Known type but factory failed — preserve opaque JSON like unknown.
                    raw->addUnknownBehaviour(entry);
                }
            }
            else
            {
                raw->addUnknownBehaviour(entry);
            }
        }
    }

    if (json.contains("children") && json["children"].is_array())
    {
        for (const auto& child : json["children"])
        {
            if (!loadNode(child, *raw, aspect, catalog, untexturedMaterial, behaviourSystem, behaviourCtx))
            {
                return nullptr;
            }
        }
    }

    return raw;
}

nlohmann::json jsonNumber(float value)
{
    if (std::isfinite(value) && std::fabs(value - std::round(value)) < 1e-5f)
    {
        return static_cast<int>(std::lround(value));
    }
    return value;
}

nlohmann::json jsonVec3(const vector3& value)
{
    return nlohmann::json::array({jsonNumber(value.x), jsonNumber(value.y), jsonNumber(value.z)});
}

// Omitted while the sky is off and still at its defaults, so older scenes save unchanged.
// A sky that was tuned and then switched off keeps its colours and its picture.
void writeSky(nlohmann::json& lighting, const SkySettings& sky, const SkyImageSettings& image)
{
    bool anyFace = false;
    for (const std::string& face : image.faces)
    {
        anyFace = anyFace || !face.empty();
    }
    const bool noPicture = image.panorama.empty() && !anyFace && std::fabs(image.rotation) < 1e-5f;
    const SkySettings defaults;
    const auto same = [](const vector3& a, const vector3& b) {
        return std::fabs(a.x - b.x) < 1e-5f && std::fabs(a.y - b.y) < 1e-5f && std::fabs(a.z - b.z) < 1e-5f;
    };
    const bool untouched = same(sky.zenith, defaults.zenith) && same(sky.horizon, defaults.horizon) &&
                           same(sky.ground, defaults.ground) &&
                           std::fabs(sky.intensity - defaults.intensity) < 1e-5f &&
                           std::fabs(sky.ambientIntensity - defaults.ambientIntensity) < 1e-5f &&
                           std::fabs(sky.sunSize - defaults.sunSize) < 1e-5f && sky.occlusion == defaults.occlusion;
    if (!sky.enabled && untouched && noPicture)
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["enabled"] = sky.enabled;
    json["zenith"] = jsonVec3(sky.zenith);
    json["horizon"] = jsonVec3(sky.horizon);
    json["ground"] = jsonVec3(sky.ground);
    json["intensity"] = jsonNumber(sky.intensity);
    json["ambientIntensity"] = jsonNumber(sky.ambientIntensity);
    json["sunSize"] = jsonNumber(sky.sunSize);
    json["occlusion"] = sky.occlusion;
    // The picture's keys only when it has one, so a sky of three colours saves as before.
    if (!image.panorama.empty())
    {
        json["panorama"] = image.panorama;
    }
    if (anyFace)
    {
        nlohmann::json faces = nlohmann::json::object();
        for (int face = 0; face < kSkyFaceCount; ++face)
        {
            if (!image.faces[face].empty())
            {
                faces[skyFaceName(face)] = image.faces[face];
            }
        }
        json["faces"] = faces;
    }
    if (std::fabs(image.rotation) >= 1e-5f)
    {
        json["rotation"] = jsonNumber(image.rotation);
    }
    lighting["sky"] = json;
}

// Omitted while the fog is off and still at its defaults, so older scenes save unchanged.
// A fog that was tuned and then switched off keeps its values.
void writeFog(nlohmann::json& lighting, const FogSettings& settings)
{
    const FogSettings fog = sanitizeFog(settings);
    const FogSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    const bool untouched = fog.mode == defaults.mode && same(fog.color.x, defaults.color.x) &&
                           same(fog.color.y, defaults.color.y) && same(fog.color.z, defaults.color.z) &&
                           fog.skyColor == defaults.skyColor && same(fog.density, defaults.density) &&
                           same(fog.start, defaults.start) && same(fog.end, defaults.end) &&
                           same(fog.height, defaults.height) && same(fog.heightFalloff, defaults.heightFalloff) &&
                           same(fog.maxOpacity, defaults.maxOpacity) && same(fog.sunGlow, defaults.sunGlow) &&
                           same(fog.sunGlowFocus, defaults.sunGlowFocus) && same(fog.shadow, defaults.shadow) &&
                           same(fog.lightGlow, defaults.lightGlow);
    if (!fog.enabled && untouched)
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["enabled"] = fog.enabled;
    json["mode"] = fogModeId(fog.mode);
    json["color"] = jsonVec3(fog.color);
    json["skyColor"] = fog.skyColor;
    json["density"] = jsonNumber(fog.density);
    json["start"] = jsonNumber(fog.start);
    json["end"] = jsonNumber(fog.end);
    json["height"] = jsonNumber(fog.height);
    json["heightFalloff"] = jsonNumber(fog.heightFalloff);
    json["maxOpacity"] = jsonNumber(fog.maxOpacity);
    json["sunGlow"] = jsonNumber(fog.sunGlow);
    json["sunGlowFocus"] = jsonNumber(fog.sunGlowFocus);
    // Written only when asked for: a scene that never set it stays as it was.
    if (fog.shadow > 0.f)
    {
        json["shadow"] = jsonNumber(fog.shadow);
    }
    if (fog.lightGlow > 0.f)
    {
        json["lightGlow"] = jsonNumber(fog.lightGlow);
    }
    lighting["fog"] = json;
}

// Omitted while the shafts are off and at their defaults, as the fog is.
void writeLightShafts(nlohmann::json& lighting, const LightShaftSettings& settings)
{
    const LightShaftSettings shafts = sanitizeLightShafts(settings);
    const LightShaftSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    const bool untouched = same(shafts.intensity, defaults.intensity) && same(shafts.density, defaults.density) &&
                           same(shafts.distance, defaults.distance) && same(shafts.anisotropy, defaults.anisotropy);
    if (!shafts.enabled && untouched)
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["enabled"] = shafts.enabled;
    json["intensity"] = jsonNumber(shafts.intensity);
    json["density"] = jsonNumber(shafts.density);
    json["distance"] = jsonNumber(shafts.distance);
    json["anisotropy"] = jsonNumber(shafts.anisotropy);
    lighting["lightShafts"] = json;
}

// Omitted while the scene names no table, so a scene with no grade saves unchanged. The
// second table and its amount only when it names one.
void writeGrade(nlohmann::json& lighting, const ColorGradeSettings& grade, const ColorGradeBlend& blend)
{
    if (grade.lut.empty() && blend.lut.empty())
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["lut"] = grade.lut;
    json["strength"] = jsonNumber(clampGradeStrength(grade.strength));
    if (!blend.lut.empty())
    {
        json["blendLut"] = blend.lut;
        json["blend"] = jsonNumber(clampGradeStrength(blend.amount));
    }
    lighting["grade"] = json;
}

// Omitted while every value is the default, so a scene of another style saves unchanged.
void writeSoftToon(nlohmann::json& lighting, const SoftToonSettings& settings)
{
    const SoftToonSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    if (same(settings.shade.x, defaults.shade.x) && same(settings.shade.y, defaults.shade.y) &&
        same(settings.shade.z, defaults.shade.z) && same(settings.threshold, defaults.threshold) &&
        same(settings.edge, defaults.edge) && same(settings.rim, defaults.rim) &&
        same(settings.ink.x, defaults.ink.x) && same(settings.ink.y, defaults.ink.y) &&
        same(settings.ink.z, defaults.ink.z) && same(settings.line, defaults.line))
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["shade"] = jsonVec3(settings.shade);
    json["threshold"] = jsonNumber(settings.threshold);
    json["edge"] = jsonNumber(settings.edge);
    json["rim"] = jsonNumber(settings.rim);
    json["ink"] = jsonVec3(settings.ink);
    json["line"] = jsonNumber(settings.line);
    lighting["softToon"] = json;
}

// Omitted while every value is the default, so a scene of another style saves unchanged.
void writeWatercolor(nlohmann::json& lighting, const WatercolorSettings& settings)
{
    const WatercolorSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    if (same(settings.vignette, defaults.vignette) && same(settings.hatchInterval, defaults.hatchInterval) &&
        same(settings.fadeDistance, defaults.fadeDistance) && same(settings.hatch, defaults.hatch) &&
        same(settings.line, defaults.line) && same(settings.shade.x, defaults.shade.x) &&
        same(settings.shade.y, defaults.shade.y) && same(settings.shade.z, defaults.shade.z) &&
        same(settings.ink.x, defaults.ink.x) && same(settings.ink.y, defaults.ink.y) &&
        same(settings.ink.z, defaults.ink.z) && same(settings.boil, defaults.boil) &&
        same(settings.paperInterval, defaults.paperInterval) && settings.surface == defaults.surface)
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["vignette"] = jsonNumber(settings.vignette);
    json["hatchInterval"] = jsonNumber(settings.hatchInterval);
    json["fadeDistance"] = jsonNumber(settings.fadeDistance);
    json["shade"] = jsonVec3(settings.shade);
    json["hatch"] = jsonNumber(settings.hatch);
    json["line"] = jsonNumber(settings.line);
    json["ink"] = jsonVec3(settings.ink);
    json["boil"] = jsonNumber(settings.boil);
    json["paperInterval"] = jsonNumber(settings.paperInterval);
    json["surface"] = watercolorSurfaceId(settings.surface);
    lighting["watercolor"] = json;
}

// Omitted while every value is the default, so a scene of another style saves unchanged.
void writePencil(nlohmann::json& lighting, const PencilSettings& settings)
{
    const PencilSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    if (settings.tones == defaults.tones && same(settings.line, defaults.line) &&
        same(settings.shade.x, defaults.shade.x) && same(settings.shade.y, defaults.shade.y) &&
        same(settings.shade.z, defaults.shade.z) && same(settings.ink.x, defaults.ink.x) &&
        same(settings.ink.y, defaults.ink.y) && same(settings.ink.z, defaults.ink.z) &&
        same(settings.boil, defaults.boil) && same(settings.redrawInterval, defaults.redrawInterval) &&
        same(settings.fadeDistance, defaults.fadeDistance) && same(settings.clouds, defaults.clouds) &&
        settings.surface == defaults.surface)
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["clouds"] = jsonNumber(settings.clouds);
    json["tones"] = settings.tones;
    json["shade"] = jsonVec3(settings.shade);
    json["line"] = jsonNumber(settings.line);
    json["ink"] = jsonVec3(settings.ink);
    json["boil"] = jsonNumber(settings.boil);
    json["redrawInterval"] = jsonNumber(settings.redrawInterval);
    json["fadeDistance"] = jsonNumber(settings.fadeDistance);
    json["surface"] = watercolorSurfaceId(settings.surface);
    lighting["pencil"] = json;
}

// Omitted while every value is the default, so a scene of another style saves unchanged.
void writeToon(nlohmann::json& lighting, const ToonSettings& settings)
{
    const ToonSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    if (same(settings.litThreshold, defaults.litThreshold) && same(settings.midThreshold, defaults.midThreshold) &&
        same(settings.midTone, defaults.midTone) && same(settings.brightness, defaults.brightness) &&
        same(settings.shade.x, defaults.shade.x) && same(settings.shade.y, defaults.shade.y) &&
        same(settings.shade.z, defaults.shade.z) && same(settings.highlight, defaults.highlight) &&
        same(settings.rim, defaults.rim) && same(settings.highlightSize, defaults.highlightSize) &&
        same(settings.rimWidth, defaults.rimWidth))
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["litThreshold"] = jsonNumber(settings.litThreshold);
    json["midThreshold"] = jsonNumber(settings.midThreshold);
    json["midTone"] = jsonNumber(settings.midTone);
    json["brightness"] = jsonNumber(settings.brightness);
    json["shade"] = jsonVec3(settings.shade);
    json["highlight"] = jsonNumber(settings.highlight);
    json["rim"] = jsonNumber(settings.rim);
    json["highlightSize"] = jsonNumber(settings.highlightSize);
    json["rimWidth"] = jsonNumber(settings.rimWidth);
    lighting["toon"] = json;
}

// Omitted while every value is the default, so a scene of another style saves unchanged.
void writeComic(nlohmann::json& lighting, const ComicSettings& settings)
{
    const ComicSettings defaults;
    const auto same = [](float a, float b) { return std::fabs(a - b) < 1e-5f; };
    if (same(settings.threshold, defaults.threshold) && same(settings.shade.x, defaults.shade.x) &&
        same(settings.shade.y, defaults.shade.y) && same(settings.shade.z, defaults.shade.z) &&
        same(settings.ink.x, defaults.ink.x) && same(settings.ink.y, defaults.ink.y) &&
        same(settings.ink.z, defaults.ink.z) && same(settings.line, defaults.line) &&
        same(settings.detail, defaults.detail) && same(settings.highlight, defaults.highlight) &&
        settings.lineRelative == defaults.lineRelative && same(settings.highlightSize, defaults.highlightSize) &&
        same(settings.inkFadeStart, defaults.inkFadeStart) && same(settings.inkFadeEnd, defaults.inkFadeEnd) &&
        same(settings.halftone, defaults.halftone) && same(settings.halftoneSize, defaults.halftoneSize))
    {
        return;
    }
    nlohmann::json json = nlohmann::json::object();
    json["lineRelative"] = settings.lineRelative;
    json["highlightSize"] = jsonNumber(settings.highlightSize);
    json["inkFadeStart"] = jsonNumber(settings.inkFadeStart);
    json["inkFadeEnd"] = jsonNumber(settings.inkFadeEnd);
    json["halftone"] = jsonNumber(settings.halftone);
    json["halftoneSize"] = jsonNumber(settings.halftoneSize);
    json["threshold"] = jsonNumber(settings.threshold);
    json["shade"] = jsonVec3(settings.shade);
    json["ink"] = jsonVec3(settings.ink);
    json["line"] = jsonNumber(settings.line);
    json["detail"] = jsonNumber(settings.detail);
    json["highlight"] = jsonNumber(settings.highlight);
    lighting["comic"] = json;
}

bool nearlyEqual(float a, float b)
{
    return std::fabs(a - b) < 1e-5f;
}

bool nearlyEqual(const vector3& a, const vector3& b)
{
    return nearlyEqual(a.x, b.x) && nearlyEqual(a.y, b.y) && nearlyEqual(a.z, b.z);
}

const char* lightTypeName(LightType type)
{
    switch (type)
    {
    case LightType::Directional:
        return "directional";
    case LightType::Spot:
        return "spot";
    case LightType::Point:
    default:
        return "point";
    }
}

const char* shadowTypeName(ShadowType type)
{
    return type == ShadowType::Hard ? "hard" : "soft";
}

const char* shadowQualityName(ShadowQuality quality)
{
    switch (quality)
    {
    case ShadowQuality::Low:
        return "low";
    case ShadowQuality::Medium:
        return "medium";
    case ShadowQuality::High:
    default:
        return "high";
    }
}

nlohmann::json writeNodeObject(
    const NodeObject& object,
    const std::unordered_map<const Mesh*, std::string>& meshIds,
    const std::unordered_map<const Material*, std::string>& materialIds,
    const Material* untextured)
{
    nlohmann::json json = nlohmann::json::object();
    if (const GameObject* gameObject = object.asGameObject())
    {
        json["type"] = "mesh";
        auto meshIt = meshIds.find(gameObject->mesh());
        if (meshIt == meshIds.end())
        {
            logError("Save: mesh instance has no catalog id");
            return nlohmann::json();
        }
        json["id"] = meshIt->second;
        if (gameObject->layer() != kLayerDefault)
        {
            json["layer"] = gameObject->layer();
        }

        std::vector<std::string> ids;
        for (Material* material : gameObject->materials())
        {
            if (!material || material == untextured)
            {
                continue;
            }
            auto materialIt = materialIds.find(material);
            if (materialIt == materialIds.end())
            {
                logError("Save: material instance has no catalog id");
                return nlohmann::json();
            }
            ids.push_back(materialIt->second);
        }
        if (ids.size() == 1)
        {
            json["material"] = ids.front();
        }
        else if (ids.size() > 1)
        {
            json["materials"] = ids;
        }
        if (gameObject->dissolve() > 1e-5f)
        {
            json["dissolve"] = jsonNumber(gameObject->dissolve());
        }
        if (gameObject->dissolveStyle() == DissolveStyle::Edge)
        {
            json["dissolveStyle"] = "edge";
        }
        else if (gameObject->dissolveStyle() == DissolveStyle::Chunks)
        {
            json["dissolveStyle"] = "chunks";
        }
        else if (gameObject->dissolveStyle() == DissolveStyle::Sweep)
        {
            json["dissolveStyle"] = "sweep";
        }
        else if (gameObject->dissolveStyle() == DissolveStyle::Noise)
        {
            json["dissolveStyle"] = "noise";
        }
        if (!nearlyEqual(gameObject->dissolveEdgeColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["dissolveEdge"] = jsonVec3(gameObject->dissolveEdgeColor());
        }
        if (gameObject->highlight() > 1e-5f)
        {
            json["highlight"] = jsonNumber(gameObject->highlight());
        }
        if (!nearlyEqual(gameObject->highlightColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["highlightColor"] = jsonVec3(gameObject->highlightColor());
        }
        if (gameObject->outline())
        {
            json["outline"] = true;
        }
        if (!nearlyEqual(gameObject->outlineColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["outlineColor"] = jsonVec3(gameObject->outlineColor());
        }
        if (gameObject->water())
        {
            json["water"] = true;
        }
        if (!nearlyEqual(gameObject->waterColor(), vector3{0.15f, 0.45f, 0.55f}))
        {
            json["waterColor"] = jsonVec3(gameObject->waterColor());
        }
        if (gameObject->fresnel())
        {
            json["fresnel"] = true;
            if (!nearlyEqual(gameObject->fresnelColor(), vector3{1.f, 1.f, 1.f}))
            {
                json["fresnelColor"] = jsonVec3(gameObject->fresnelColor());
            }
            if (std::fabs(gameObject->fresnelIntensity() - 1.f) > 1.0e-4f)
            {
                json["fresnelIntensity"] = jsonNumber(gameObject->fresnelIntensity());
            }
        }
        if (gameObject->decal())
        {
            json["decal"] = true;
        }
        if (gameObject->ghost() > 1e-5f)
        {
            json["ghost"] = jsonNumber(gameObject->ghost());
        }
        if (!nearlyEqual(gameObject->ghostColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["ghostColor"] = jsonVec3(gameObject->ghostColor());
        }
        return json;
    }

    if (const Light* light = object.asLight())
    {
        json["type"] = "light";
        json["lightType"] = lightTypeName(light->type());
        json["color"] = jsonVec3(light->color());
        json["intensity"] = jsonNumber(light->intensity());
        json["range"] = jsonNumber(light->range());
        if (light->type() == LightType::Spot)
        {
            json["innerCone"] = jsonNumber(light->innerCone());
            json["outerCone"] = jsonNumber(light->outerCone());
        }
        json["castShadows"] = light->castShadows();
        json["shadowType"] = shadowTypeName(light->shadowType());
        json["shadowStrength"] = jsonNumber(light->shadowStrength());
        json["shadowQuality"] = shadowQualityName(light->shadowQuality());
        if (light->type() == LightType::Directional)
        {
            json["angularDiameter"] = jsonNumber(light->angularDiameter());
        }
        // Written only when asked for.
        if (light->shafts() > 0.f)
        {
            json["shafts"] = jsonNumber(light->shafts());
        }
        return json;
    }

    if (const Camera* camera = object.asCamera())
    {
        json["type"] = "camera";
        if (camera->orthographic())
        {
            json["projection"] = "orthographic";
            json["orthoSize"] = jsonNumber(camera->orthoSize());
        }
        if (camera->pixelsPerUnit() > 0.f)
        {
            json["pixelsPerUnit"] = jsonNumber(camera->pixelsPerUnit());
        }
        if (camera->integerZoom() != 1)
        {
            json["integerZoom"] = camera->integerZoom();
        }
        json["fov"] = jsonNumber(camera->fovY());
        json["near"] = jsonNumber(camera->nearPlane());
        json["far"] = jsonNumber(camera->farPlane());
        // Written only when asked for: a scene that never set it stays as it was.
        if (camera->drawToFarPlane())
        {
            json["drawToFarPlane"] = true;
        }
        json["enabled"] = camera->enabled();
        json["priority"] = camera->priority();
        json["cullingMask"] = camera->cullingMask();
        json["background"] = jsonVec3(camera->background());
        json["postProcessEnabled"] = camera->postProcess().enabled();
        if (!camera->postProcess().empty())
        {
            json["postProcess"] = nlohmann::json::array();
            for (const auto& pass : camera->postProcess().passes())
            {
                nlohmann::json entry = {{"name", pass.name}, {"enabled", pass.enabled}};
                if (pass.name == "bloom")
                {
                    const BloomSettings& bloom = camera->bloomSettings();
                    entry["strength"] = jsonNumber(bloom.strength);
                    entry["threshold"] = jsonNumber(bloom.threshold);
                    entry["knee"] = jsonNumber(bloom.knee);
                    entry["clamp"] = jsonNumber(bloom.clamp);
                }
                else if (pass.name == "ambientOcclusion")
                {
                    entry["mode"] = pass.mode.empty() ? "ssao" : pass.mode;
                }
                else if (pass.name == "depthOfField")
                {
                    const DepthOfFieldSettings& focus = camera->depthOfField();
                    entry["focusDistance"] = jsonNumber(focus.focusDistance);
                    entry["focusRange"] = jsonNumber(focus.focusRange);
                    entry["blurRange"] = jsonNumber(focus.blurRange);
                    entry["maxBlur"] = jsonNumber(focus.maxBlur);
                    if (focus.nearBlurRange > 0.f)
                    {
                        entry["nearBlurRange"] = jsonNumber(focus.nearBlurRange);
                    }
                    if (!camera->focusNode().empty())
                    {
                        entry["focusNode"] = camera->focusNode();
                    }
                }
                else if (pass.name == "vignette")
                {
                    entry["strength"] = jsonNumber(camera->vignette().strength);
                }
                json["postProcess"].push_back(std::move(entry));
            }
        }
        return json;
    }

    if (const ParticleEmitter* emitter = object.asParticleEmitter())
    {
        json["type"] = "particles";
        json["rate"] = jsonNumber(emitter->rate());
        json["lifetimeMin"] = jsonNumber(emitter->lifetimeMin());
        json["lifetimeMax"] = jsonNumber(emitter->lifetimeMax());
        json["lifetime"] = jsonNumber(emitter->lifetimeMax());
        json["sizeMin"] = jsonNumber(emitter->sizeMin());
        json["sizeMax"] = jsonNumber(emitter->sizeMax());
        json["size"] = jsonNumber(emitter->sizeMax());
        json["rotationMin"] = jsonNumber(emitter->rotationMin());
        json["rotationMax"] = jsonNumber(emitter->rotationMax());
        json["velocity"] = jsonVec3(emitter->velocity());
        json["speedMin"] = jsonNumber(emitter->speedMin());
        json["speedMax"] = jsonNumber(emitter->speedMax());
        json["spread"] = jsonNumber(emitter->spread());
        json["color"] = jsonVec3(emitter->color());
        json["alphaStart"] = jsonNumber(emitter->alphaStart());
        auto saveFloatOverLifetime = [](const FloatOverLifetimeModule& module) {
            nlohmann::json blob = nlohmann::json::object();
            blob["enabled"] = module.enabled;
            blob["mode"] = curveModeName(module.curve.mode);
            blob["constant"] = jsonNumber(module.curve.constant);
            // The keys of a curve are written only when it has any.
            const auto saveKeys = [](const AnimCurve& curve) {
                nlohmann::json keys = nlohmann::json::array();
                for (const AnimCurve::Key& key : curve.keys)
                {
                    nlohmann::json entry = {{"t", jsonNumber(key.t)}, {"v", jsonNumber(key.v)}};
                    if (key.interp != CurveInterp::Linear)
                    {
                        entry["interp"] = curveInterpName(key.interp);
                    }
                    if (!key.autoTangent)
                    {
                        entry["in"] = jsonNumber(key.inTangent);
                        entry["out"] = jsonNumber(key.outTangent);
                    }
                    keys.push_back(std::move(entry));
                }
                return keys;
            };
            blob["keys"] = saveKeys(module.curve.curve);
            if (module.curve.random())
            {
                blob["constantMax"] = jsonNumber(module.curve.constantMax);
                blob["keysMax"] = saveKeys(module.curve.curveMax);
            }
            return blob;
        };
        auto saveColorOverLifetime = [](const ColorOverLifetimeModule& module) {
            nlohmann::json blob = nlohmann::json::object();
            blob["enabled"] = module.enabled;
            nlohmann::json keys = nlohmann::json::array();
            for (const ColorGradient::Key& key : module.gradient.keys)
            {
                nlohmann::json entry = {
                    {"t", jsonNumber(key.t)},
                    {"rgb", jsonVec3(key.rgb)},
                };
                if (key.a != 1.f)
                {
                    entry["a"] = jsonNumber(key.a);
                }
                keys.push_back(std::move(entry));
            }
            blob["keys"] = std::move(keys);
            if (module.random)
            {
                nlohmann::json keysMax = nlohmann::json::array();
                for (const ColorGradient::Key& key : module.gradientMax.keys)
                {
                    nlohmann::json entry = {
                        {"t", jsonNumber(key.t)},
                        {"rgb", jsonVec3(key.rgb)},
                    };
                    if (key.a != 1.f)
                    {
                        entry["a"] = jsonNumber(key.a);
                    }
                    keysMax.push_back(std::move(entry));
                }
                blob["random"] = true;
                blob["keysMax"] = std::move(keysMax);
            }
            return blob;
        };
        if (emitter->pivotX() != 0.f || emitter->pivotY() != 0.f)
        {
            json["pivot"] = {jsonNumber(emitter->pivotX()), jsonNumber(emitter->pivotY())};
        }
        if (emitter->immortal())
        {
            json["immortal"] = true;
        }
        if (emitter->uvRectSet())
        {
            const float* part = emitter->uvRect();
            json["uvRect"] = {jsonNumber(part[0]), jsonNumber(part[1]), jsonNumber(part[2]), jsonNumber(part[3])};
        }
        if (emitter->corners().enabled)
        {
            const ParticleEmitter::CardCorners& corners = emitter->corners();
            nlohmann::json positions = nlohmann::json::array();
            nlohmann::json colors = nlohmann::json::array();
            for (int c = 0; c < 4; ++c)
            {
                positions.push_back({jsonNumber(corners.position[c][0]), jsonNumber(corners.position[c][1])});
                colors.push_back(
                    {jsonNumber(corners.color[c][0]), jsonNumber(corners.color[c][1]), jsonNumber(corners.color[c][2]),
                     jsonNumber(corners.color[c][3])});
            }
            json["corners"] = {{"enabled", true}, {"positions", std::move(positions)}, {"colors", std::move(colors)}};
        }
        if (emitter->alphaRandom())
        {
            json["alphaRandom"] = true;
            json["alphaMax"] = jsonNumber(emitter->alphaMax());
        }
        if (emitter->colorRandom())
        {
            json["colorRandom"] = true;
            json["colorMax"] = jsonVec3(emitter->colorMax());
        }
        if (emitter->simulationSpeed() != 1.f)
        {
            json["simulationSpeed"] = jsonNumber(emitter->simulationSpeed());
        }
        if (emitter->startDelay() > 0.f)
        {
            json["startDelay"] = jsonNumber(emitter->startDelay());
        }
        if (emitter->velocityRangeMin().lengthSquared() > 0.f || emitter->velocityRangeMax().lengthSquared() > 0.f)
        {
            json["velocityRange"] = {
                {"min", jsonVec3(emitter->velocityRangeMin())}, {"max", jsonVec3(emitter->velocityRangeMax())}};
        }
        if (emitter->accelerationRangeMin().lengthSquared() > 0.f ||
            emitter->accelerationRangeMax().lengthSquared() > 0.f)
        {
            json["accelerationRange"] = {
                {"min", jsonVec3(emitter->accelerationRangeMin())},
                {"max", jsonVec3(emitter->accelerationRangeMax())}};
        }
        const auto saveAxisCurve = [&](const FloatCurve& curve) {
            FloatOverLifetimeModule module;
            module.enabled = true;
            module.curve = curve;
            nlohmann::json blob = saveFloatOverLifetime(module);
            blob.erase("enabled");
            return blob;
        };
        if (emitter->positionOverLifetime().enabled)
        {
            const ParticleEmitter::PositionOverLifetime& path = emitter->positionOverLifetime();
            json["positionOverLifetime"] = {
                {"enabled", true},
                {"x", saveAxisCurve(path.x)},
                {"y", saveAxisCurve(path.y)},
                {"z", saveAxisCurve(path.z)},
            };
        }
        if (emitter->rotation3D().enabled)
        {
            const ParticleEmitter::Rotation3D& turn = emitter->rotation3D();
            nlohmann::json blob = {
                {"enabled", true},
                {"startMin", jsonVec3(turn.startMin)},
                {"startMax", jsonVec3(turn.startMax)},
                {"velocityMin", jsonVec3(turn.velocityMin)},
                {"velocityMax", jsonVec3(turn.velocityMax)},
                {"accelerationMin", jsonVec3(turn.accelerationMin)},
                {"accelerationMax", jsonVec3(turn.accelerationMax)},
            };
            if (turn.curves)
            {
                blob["curves"] = true;
                blob["x"] = saveAxisCurve(turn.x);
                blob["y"] = saveAxisCurve(turn.y);
                blob["z"] = saveAxisCurve(turn.z);
            }
            if (turn.aboutAxis)
            {
                blob["aboutAxis"] = true;
                blob["axisMin"] = jsonVec3(turn.axisMin);
                blob["axisMax"] = jsonVec3(turn.axisMax);
            }
            json["rotation3D"] = std::move(blob);
        }
        if (emitter->flipU() > 0.f)
        {
            json["flipU"] = jsonNumber(emitter->flipU());
        }
        if (emitter->frameBlend())
        {
            json["frameBlend"] = true;
        }
        if (emitter->emission() != 1.f)
        {
            json["emission"] = jsonNumber(emitter->emission());
        }
        if (emitter->softDistance() > 0.f)
        {
            json["softDistance"] = jsonNumber(emitter->softDistance());
        }
        if (emitter->cameraFadeNear() != 0.f || emitter->cameraFadeFar() != 0.f)
        {
            json["cameraFade"] = {jsonNumber(emitter->cameraFadeNear()), jsonNumber(emitter->cameraFadeFar())};
        }
        if (emitter->uvScrollU() != 0.f || emitter->uvScrollV() != 0.f)
        {
            json["uvScroll"] = {jsonNumber(emitter->uvScrollU()), jsonNumber(emitter->uvScrollV())};
        }
        if (emitter->ring().enabled)
        {
            const ParticleEmitter::RingSettings& ring = emitter->ring();
            FloatOverLifetimeModule shape;
            shape.enabled = true;
            shape.curve = ring.inner;
            nlohmann::json blob = saveFloatOverLifetime(shape);
            const auto color = [](const float* from) {
                return nlohmann::json::array(
                    {jsonNumber(from[0]), jsonNumber(from[1]), jsonNumber(from[2]), jsonNumber(from[3])});
            };
            blob["segments"] = ring.segments;
            blob["arc"] = jsonNumber(ring.arc);
            blob["middle"] = jsonNumber(ring.middle);
            blob["innerHeight"] = jsonNumber(ring.innerHeight);
            blob["outerHeight"] = jsonNumber(ring.outerHeight);
            blob["innerColor"] = color(ring.innerColor);
            blob["middleColor"] = color(ring.middleColor);
            blob["outerColor"] = color(ring.outerColor);
            if (ring.colorMode != ParticleEmitter::RingColors::Fixed)
            {
                blob["colorMode"] = ParticleEmitter::ringColorsName(ring.colorMode);
                blob["innerColorEnd"] = color(ring.innerColorEnd);
                blob["middleColorEnd"] = color(ring.middleColorEnd);
                blob["outerColorEnd"] = color(ring.outerColorEnd);
            }
            blob["uv"] = ParticleEmitter::ringUvName(ring.uv);
            blob["uvRepeat"] = jsonNumber(ring.uvRepeat);
            json["ring"] = std::move(blob);
        }
        if (emitter->parentParticles().enabled)
        {
            const ParticleEmitter::ParentParticles& link = emitter->parentParticles();
            json["parentParticles"] = {
                {"enabled", true},
                {"position", ParticleEmitter::inheritName(link.position)},
                {"rotation", ParticleEmitter::inheritName(link.rotation)},
                {"scale", ParticleEmitter::inheritName(link.scale)},
                {"color", ParticleEmitter::inheritName(link.color)},
                {"inheritVelocity", jsonNumber(link.inheritVelocity)},
                {"dieWithParent", link.dieWithParent},
            };
            if (link.emitOn != ParticleEmitter::Feed::Life)
            {
                json["parentParticles"]["emitOn"] = ParticleEmitter::feedName(link.emitOn);
            }
        }
        if (!emitter->secondTexture().file.empty())
        {
            const ParticleEmitter::SecondTexture& second = emitter->secondTexture();
            json["secondTexture"] = {
                {"file", second.file},
                {"mode", ParticleEmitter::secondTextureModeName(second.mode)},
                {"strength", jsonNumber(second.strength)},
                {"scale", {jsonNumber(second.scaleU), jsonNumber(second.scaleV)}},
                {"scroll", {jsonNumber(second.scrollU), jsonNumber(second.scrollV)}},
            };
        }
        if (emitter->cutoff().enabled)
        {
            const ParticleEmitter::CutoffSettings& cutoff = emitter->cutoff();
            FloatOverLifetimeModule shape;
            shape.enabled = true;
            shape.curve = cutoff.threshold;
            nlohmann::json blob = saveFloatOverLifetime(shape);
            blob["edgeWidth"] = jsonNumber(cutoff.edgeWidth);
            blob["edgeColor"] = jsonVec3(cutoff.edgeColor);
            blob["edgeIntensity"] = jsonNumber(cutoff.edgeIntensity);
            json["cutoff"] = std::move(blob);
        }
        if (emitter->killRule().shape != ParticleEmitter::KillShape::None)
        {
            const ParticleEmitter::KillRule& rule = emitter->killRule();
            json["killRule"] = {
                {"shape", ParticleEmitter::killShapeName(rule.shape)},
                {"center", jsonVec3(rule.center)},
                {"size", jsonVec3(rule.size)},
                {"normal", jsonVec3(rule.normal)},
                {"killInside", rule.killInside},
                {"worldSpace", rule.worldSpace},
            };
        }
        if (!emitter->forces().empty())
        {
            nlohmann::json forces = nlohmann::json::array();
            for (const ParticleEmitter::ForceField& field : emitter->forces())
            {
                nlohmann::json entry = {
                    {"enabled", field.enabled},
                    {"type", particleForceTypeName(field.type)},
                    {"strength", jsonNumber(field.strength)},
                    {"position", jsonVec3(field.position)},
                    {"axis", jsonVec3(field.axis)},
                    {"worldSpace", field.worldSpace},
                    {"falloff", particleForceFalloffName(field.falloff)},
                    {"radius", jsonNumber(field.radius)},
                    {"minRadius", jsonNumber(field.minRadius)},
                    {"power", jsonNumber(field.power)},
                    {"coneAngle", jsonNumber(field.coneAngle)},
                    {"frequency", jsonNumber(field.frequency)},
                    {"scrollSpeed", jsonNumber(field.scrollSpeed)},
                };
                if (field.overLifetime.enabled)
                {
                    entry["overLifetime"] = saveFloatOverLifetime(field.overLifetime);
                }
                forces.push_back(std::move(entry));
            }
            json["forces"] = std::move(forces);
        }
        if (emitter->lod().enabled || !emitter->lod().levels.empty())
        {
            nlohmann::json levels = nlohmann::json::array();
            for (const ParticleEmitter::LodLevel& level : emitter->lod().levels)
            {
                nlohmann::json entry = {
                    {"distance", jsonNumber(level.distance)},
                    {"rateScale", jsonNumber(level.rateScale)},
                    {"hidden", level.hidden},
                };
                if (level.emitWhileHidden)
                {
                    entry["emitWhileHidden"] = true;
                }
                levels.push_back(std::move(entry));
            }
            json["lod"] = {{"enabled", emitter->lod().enabled}, {"levels", std::move(levels)}};
        }
        json["sizeOverLifetime"] = saveFloatOverLifetime(emitter->sizeOverLifetime());
        if (emitter->sizeSeparateAxes())
        {
            json["sizeSeparateAxes"] = true;
            json["sizeOverLifetimeY"] = saveFloatOverLifetime(emitter->sizeOverLifetimeY());
            json["sizeOverLifetimeZ"] = saveFloatOverLifetime(emitter->sizeOverLifetimeZ());
        }
        if (emitter->size3D())
        {
            json["size3D"] = true;
            json["size3DMin"] = jsonVec3(emitter->size3DMin());
            json["size3DMax"] = jsonVec3(emitter->size3DMax());
        }
        {
            const ParticleEmitter::LimitVelocitySettings& limit = emitter->limitVelocity();
            if (limit.enabled || limit.drag > 0.f)
            {
                FloatOverLifetimeModule shape;
                shape.enabled = limit.enabled;
                shape.curve = limit.limit;
                nlohmann::json blob = saveFloatOverLifetime(shape);
                blob["dampen"] = jsonNumber(limit.dampen);
                blob["drag"] = jsonNumber(limit.drag);
                json["limitVelocity"] = std::move(blob);
            }
        }
        if (emitter->frameOverTime().enabled)
        {
            json["frameOverTime"] = saveFloatOverLifetime(emitter->frameOverTime());
            json["sheetCycles"] = jsonNumber(emitter->sheetCycles());
        }
        json["colorOverLifetime"] = saveColorOverLifetime(emitter->colorOverLifetime());
        json["alphaOverLifetime"] = saveFloatOverLifetime(emitter->alphaOverLifetime());
        json["velocityOverLifetime"] = saveFloatOverLifetime(emitter->velocityOverLifetime());
        json["rotationOverLifetime"] = saveFloatOverLifetime(emitter->rotationOverLifetime());
        {
            const ParticleEmitter::NoiseSettings& noise = emitter->noise();
            json["noise"] = {
                {"enabled", noise.enabled},
                {"strength", jsonNumber(noise.strength)},
                {"frequency", jsonNumber(noise.frequency)},
                {"scrollSpeed", jsonNumber(noise.scrollSpeed)},
                {"octaves", noise.octaves},
                {"damping", noise.damping},
                {"positionAmount", jsonNumber(noise.positionAmount)},
                {"rotationAmount", jsonNumber(noise.rotationAmount)},
                {"sizeAmount", jsonNumber(noise.sizeAmount)},
                {"quality", particleNoiseQualityName(noise.quality)},
            };
        }
        {
            // Written once it is on or any of it was changed.
            const ParticleEmitter::RibbonSettings& ribbon = emitter->ribbon();
            const ParticleEmitter::RibbonSettings plain;
            if (ribbon.enabled || ribbon.width != plain.width || ribbon.sizeAffectsWidth != plain.sizeAffectsWidth ||
                ribbon.widthHead != plain.widthHead || ribbon.widthMiddle != plain.widthMiddle ||
                ribbon.widthTail != plain.widthTail || ribbon.uv != plain.uv || ribbon.tileLength != plain.tileLength ||
                ribbon.smooth != plain.smooth || ribbon.breakDistance != plain.breakDistance)
            {
                json["ribbon"] = {
                    {"enabled", ribbon.enabled},
                    {"width", jsonNumber(ribbon.width)},
                    {"sizeAffectsWidth", ribbon.sizeAffectsWidth},
                    {"widthHead", jsonNumber(ribbon.widthHead)},
                    {"widthMiddle", jsonNumber(ribbon.widthMiddle)},
                    {"widthTail", jsonNumber(ribbon.widthTail)},
                    {"uv", ParticleEmitter::ribbonUvName(ribbon.uv)},
                    {"tileLength", jsonNumber(ribbon.tileLength)},
                    {"smooth", ribbon.smooth},
                    {"breakDistance", jsonNumber(ribbon.breakDistance)},
                };
                if (ribbon.colors)
                {
                    const auto tint = [](const float* from) {
                        return nlohmann::json::array(
                            {jsonNumber(from[0]), jsonNumber(from[1]), jsonNumber(from[2]), jsonNumber(from[3])});
                    };
                    json["ribbon"]["colors"] = {
                        {"enabled", true},
                        {"left", tint(ribbon.leftColor)},
                        {"center", tint(ribbon.centerColor)},
                        {"right", tint(ribbon.rightColor)},
                        {"leftMiddle", tint(ribbon.leftMiddleColor)},
                        {"centerMiddle", tint(ribbon.centerMiddleColor)},
                        {"rightMiddle", tint(ribbon.rightMiddleColor)},
                    };
                }
            }
        }
        {
            const ParticleEmitter::TrailSettings& trails = emitter->trails();
            json["trails"] = {
                {"enabled", trails.enabled},
                {"lifetime", jsonNumber(trails.lifetime)},
                {"minVertexDistance", jsonNumber(trails.minVertexDistance)},
                {"width", jsonNumber(trails.width)},
                {"dieWithParticles", trails.dieWithParticles},
                {"sizeAffectsWidth", trails.sizeAffectsWidth},
                {"inheritParticleColor", trails.inheritParticleColor},
            };
        }
        {
            nlohmann::json bursts = nlohmann::json::array();
            for (const ParticleEmitter::Burst& burst : emitter->bursts())
            {
                nlohmann::json entry = {
                    {"time", jsonNumber(burst.time)},
                    {"count", burst.countMin},
                };
                if (burst.countMax != burst.countMin)
                {
                    entry["countMin"] = burst.countMin;
                    entry["countMax"] = burst.countMax;
                }
                if (burst.cycles != 1)
                {
                    entry["cycles"] = burst.cycles;
                    entry["interval"] = jsonNumber(burst.interval);
                }
                if (burst.probability < 1.f)
                {
                    entry["probability"] = jsonNumber(burst.probability);
                }
                bursts.push_back(std::move(entry));
            }
            json["bursts"] = std::move(bursts);
        }
        json["columns"] = emitter->columns();
        json["rows"] = emitter->rows();
        json["startFrame"] = emitter->startFrame();
        if (emitter->startFrameMax() != emitter->startFrame())
        {
            json["startFrameMax"] = emitter->startFrameMax();
        }
        json["frameCount"] = emitter->frameCount();
        json["fps"] = jsonNumber(emitter->fps());
        json["sheetLoop"] = emitter->sheetLoop();
        json["localSpace"] = emitter->localSpace();
        json["gravity"] = jsonNumber(emitter->gravity());
        json["gravityEnabled"] = emitter->gravityEnabled();
        json["collide"] = emitter->collide();
        json["dampen"] = jsonNumber(emitter->dampen());
        json["bounce"] = jsonNumber(emitter->bounce());
        if (emitter->dieOnCollision())
        {
            json["dieOnCollision"] = true;
        }
        json["billboard"] = emitter->billboard();
        json["renderMode"] = particleRenderModeName(emitter->renderMode());
        if (emitter->renderMode() == ParticleRenderMode::StretchedBillboard)
        {
            json["lengthScale"] = jsonNumber(emitter->lengthScale());
            json["velocityScale"] = jsonNumber(emitter->velocityScale());
        }
        if (emitter->renderAlignment() != ParticleRenderAlignment::Local)
        {
            json["renderAlignment"] = particleRenderAlignmentName(emitter->renderAlignment());
        }
        if (!emitter->meshId().empty())
        {
            json["mesh"] = emitter->meshId();
        }
        if (emitter->meshCollider() != ParticleMeshCollider::None)
        {
            json["meshCollider"] = particleMeshColliderName(emitter->meshCollider());
        }
        if (!emitter->prefabId().empty())
        {
            json["prefab"] = emitter->prefabId();
        }
        if (!emitter->collisionPrefab().empty() || !emitter->deathPrefab().empty() ||
            !emitter->birthPrefab().empty())
        {
            nlohmann::json sub = nlohmann::json::object();
            if (!emitter->birthPrefab().empty())
            {
                sub["birth"] = emitter->birthPrefab();
                if (!emitter->birthFollow())
                {
                    sub["birthFollow"] = false;
                }
            }
            if (emitter->subInheritVelocity() > 0.f)
            {
                sub["inheritVelocity"] = jsonNumber(emitter->subInheritVelocity());
            }
            if (emitter->subInheritColor())
            {
                sub["inheritColor"] = true;
            }
            if (!emitter->collisionPrefab().empty())
            {
                sub["collision"] = emitter->collisionPrefab();
            }
            if (!emitter->deathPrefab().empty())
            {
                sub["death"] = emitter->deathPrefab();
            }
            if (emitter->subEmitterLimit() != ParticleEmitter::kDefaultSubEmitterLimit)
            {
                sub["limit"] = emitter->subEmitterLimit();
            }
            json["subEmitters"] = std::move(sub);
        }
        if (!emitter->textureFile().empty())
        {
            json["texture"] = emitter->textureFile();
        }
        if (!emitter->materialId().empty())
        {
            json["material"] = emitter->materialId();
        }
        json["maxParticles"] = emitter->maxParticles();
        json["randomSeed"] = emitter->randomSeed();
        json["autoRandomSeed"] = emitter->autoRandomSeed();
        json["playing"] = emitter->playing();
        json["playMode"] = (emitter->playMode() == ParticlePlayMode::Once) ? "once" : "loop";
        json["duration"] = jsonNumber(emitter->duration());
        switch (emitter->emissionShape())
        {
        case EmissionShape::Sphere:
            json["emissionShape"] = "sphere";
            break;
        case EmissionShape::Box:
            json["emissionShape"] = "box";
            break;
        case EmissionShape::Cone:
            json["emissionShape"] = "cone";
            break;
        case EmissionShape::Circle:
            json["emissionShape"] = "circle";
            break;
        case EmissionShape::Line:
            json["emissionShape"] = "line";
            json["lineLength"] = jsonNumber(emitter->lineLength());
            break;
        case EmissionShape::Point:
        default:
            json["emissionShape"] = "point";
            break;
        }
        json["sphereRadius"] = jsonNumber(emitter->sphereRadius());
        json["boxExtents"] = jsonVec3(emitter->boxExtents());
        json["coneAngleDeg"] = jsonNumber(emitter->coneAngleDeg());
        json["coneRadius"] = jsonNumber(emitter->coneRadius());
        json["coneLength"] = jsonNumber(emitter->coneLength());
        if (emitter->emissionShape() == EmissionShape::Circle)
        {
            json["circleRadius"] = jsonNumber(emitter->circleRadius());
            json["radiusThickness"] = jsonNumber(emitter->radiusThickness());
            json["arc"] = jsonNumber(emitter->arcDeg());
            json["arcMode"] = circleArcModeName(emitter->arcMode());
            json["arcSpeed"] = jsonNumber(emitter->arcSpeed());
            if (emitter->arcMode() == CircleArcMode::Step)
            {
                json["arcSteps"] = emitter->arcSteps();
            }
        }
        if (emitter->shading() == ParticleShading::Additive)
        {
            json["shading"] = "additive";
        }
        else if (emitter->shading() == ParticleShading::Opaque)
        {
            json["shading"] = "opaque";
        }
        else if (emitter->shading() == ParticleShading::Multiply)
        {
            json["shading"] = "multiply";
        }
        else if (emitter->shading() == ParticleShading::Subtract)
        {
            json["shading"] = "subtract";
        }
        else
        {
            json["shading"] = "alpha";
        }
        json["shader"] = emitter->shader().empty() ? "particle" : emitter->shader();
        return json;
    }

    if (const Sprite* sprite = object.asSprite())
    {
        json["type"] = "sprite";
        if (!sprite->textureFile().empty())
        {
            json["texture"] = sprite->textureFile();
        }
        json["billboard"] = sprite->billboard();
        if (sprite->sortingOrder() != 0)
        {
            json["sortingOrder"] = sprite->sortingOrder();
        }
        if (sprite->ySort())
        {
            json["ySort"] = true;
        }
        json["size"] = jsonNumber(sprite->size());
        if (sprite->pixelsPerUnit() > 0.f)
        {
            json["pixelsPerUnit"] = jsonNumber(sprite->pixelsPerUnit());
        }
        if (sprite->crisp())
        {
            json["crisp"] = true;
        }
        {
            nlohmann::json spriteFx = nlohmann::json::array();
            for (int i = 0; i < Sprite::kMaxSpriteFx; ++i)
            {
                const SpriteFxOp* op = sprite->fxAt(i);
                if (!op || op->id == SpriteFx::None || op->amount <= 0.f)
                {
                    continue;
                }
                spriteFx.push_back({
                    {"name", Sprite::fxName(op->id)},
                    {"amount", jsonNumber(op->amount)},
                    {"speed", jsonNumber(op->speed)},
                });
            }
            if (!spriteFx.empty())
            {
                json["spriteFx"] = std::move(spriteFx);
                const vector3& fxColor = sprite->fxColor();
                const bool white = fxColor.x == 1.f && fxColor.y == 1.f && fxColor.z == 1.f;
                if (!white)
                {
                    json["fxColor"] = jsonVec3(fxColor);
                }
            }
        }
        json["color"] = jsonVec3(sprite->color());
        json["flipX"] = sprite->flipX();
        json["flipY"] = sprite->flipY();
        json["columns"] = sprite->columns();
        json["rows"] = sprite->rows();
        json["startFrame"] = sprite->startFrame();
        json["frameCount"] = sprite->frameCount();
        json["fps"] = jsonNumber(sprite->fps());
        json["loop"] = sprite->loop();
        json["playing"] = sprite->playing();
        json["frame"] = sprite->frame();
        if (sprite->clipCount() > 0)
        {
            nlohmann::json clips = nlohmann::json::array();
            for (int i = 0; i < sprite->clipCount(); ++i)
            {
                const SpriteClip* clip = sprite->clipAt(i);
                if (!clip)
                {
                    continue;
                }
                nlohmann::json entry = nlohmann::json::object();
                entry["name"] = clip->name;
                entry["startFrame"] = clip->startFrame;
                entry["frameCount"] = clip->frameCount;
                if (clip->fps > 0.f)
                {
                    entry["fps"] = jsonNumber(clip->fps);
                }
                if (clip->loop >= 0)
                {
                    entry["loop"] = clip->loop != 0;
                }
                if (!clip->events.empty())
                {
                    nlohmann::json events = nlohmann::json::array();
                    for (const SpriteClipEvent& event : clip->events)
                    {
                        events.push_back({{"frame", event.frame}, {"message", event.message}});
                    }
                    entry["events"] = std::move(events);
                }
                clips.push_back(std::move(entry));
            }
            json["clips"] = std::move(clips);
        }
        if (sprite->pivotX() != 0.5f || sprite->pivotY() != 0.5f)
        {
            json["pivot"] = {jsonNumber(sprite->pivotX()), jsonNumber(sprite->pivotY())};
        }
        if (!sprite->clip().empty())
        {
            json["clip"] = sprite->clip();
        }
        if (sprite->shading() == ParticleShading::Additive)
        {
            json["shading"] = "additive";
        }
        else if (sprite->shading() == ParticleShading::Opaque)
        {
            json["shading"] = "opaque";
        }
        else if (sprite->shading() == ParticleShading::Multiply)
        {
            json["shading"] = "multiply";
        }
        else
        {
            json["shading"] = "alpha";
        }
        return json;
    }

    if (const Tilemap* map = object.asTilemap())
    {
        json["type"] = "tilemap";
        if (!map->textureFile().empty())
        {
            json["texture"] = map->textureFile();
        }
        json["columns"] = map->columns();
        json["rows"] = map->rows();
        json["tileSize"] = jsonNumber(map->tileSize());
        if (map->crisp())
        {
            json["crisp"] = true;
        }
        json["width"] = map->width();
        json["height"] = map->height();
        if (map->sortingOrder() != 0)
        {
            json["sortingOrder"] = map->sortingOrder();
        }
        // The cells of a layer into an object: whole, or for a large map as runs, a tile and
        // how many cells in a row have it, since most of one is empty or the same ground.
        const auto writeCells = [](nlohmann::json& into, const std::vector<int>& cells) {
            if (static_cast<int>(cells.size()) <= Tilemap::kWholeCells)
            {
                nlohmann::json whole = nlohmann::json::array();
                for (int cell : cells)
                {
                    whole.push_back(cell);
                }
                into["cells"] = std::move(whole);
                return;
            }
            nlohmann::json runs = nlohmann::json::array();
            for (std::size_t i = 0; i < cells.size();)
            {
                std::size_t end = i + 1;
                while (end < cells.size() && cells[end] == cells[i])
                {
                    ++end;
                }
                runs.push_back(cells[i]);
                runs.push_back(end - i);
                i = end;
            }
            into["cellRuns"] = std::move(runs);
        };
        writeCells(json, map->cells());
        if (!map->layerName(0).empty())
        {
            json["layerName"] = map->layerName(0);
        }
        if (!map->layerVisible(0))
        {
            json["layerHidden"] = true;
        }
        // The layers over the first, when the map has any.
        if (map->layerCount() > 1)
        {
            nlohmann::json layers = nlohmann::json::array();
            for (int layer = 1; layer < map->layerCount(); ++layer)
            {
                nlohmann::json entry = nlohmann::json::object();
                writeCells(entry, map->layerCells(layer));
                // Not under `name`: an entry of a list that has another name than the one
                // at its place in a prefab is another thing to a linked instance, which
                // would keep the whole layer, cells and all, in place of the name alone.
                if (!map->layerName(layer).empty())
                {
                    entry["layerName"] = map->layerName(layer);
                }
                if (!map->layerVisible(layer))
                {
                    entry["layerHidden"] = true;
                }
                layers.push_back(std::move(entry));
            }
            json["layers"] = std::move(layers);
        }
        if (!map->terrains().empty())
        {
            nlohmann::json terrains = nlohmann::json::array();
            for (const TilemapTerrain& terrain : map->terrains())
            {
                terrains.push_back({{"name", terrain.name}, {"firstTile", terrain.firstTile}, {"tiles", terrain.tiles}});
            }
            json["terrains"] = std::move(terrains);
        }
        if (!map->animations().empty())
        {
            nlohmann::json animations = nlohmann::json::array();
            for (const TilemapAnimation& animation : map->animations())
            {
                animations.push_back({{"tile", animation.tile}, {"frames", animation.frames}, {"fps", jsonNumber(animation.fps)}});
            }
            json["animations"] = std::move(animations);
        }
        if (map->collision() != TilemapCollision::None)
        {
            json["collision"] = "solid";
        }
        if (!map->solidTiles().empty())
        {
            json["solid"] = map->solidTiles();
        }
        if (!map->oneWayTiles().empty())
        {
            json["oneWay"] = map->oneWayTiles();
        }
        if (!map->slopes().empty())
        {
            nlohmann::json slopes = nlohmann::json::array();
            for (const TilemapSlope& slope : map->slopes())
            {
                nlohmann::json entry = {{"tile", slope.tile}, {"left", jsonNumber(slope.left)}, {"right", jsonNumber(slope.right)}};
                if (slope.ceiling)
                {
                    entry["ceiling"] = true;
                }
                slopes.push_back(std::move(entry));
            }
            json["slopes"] = std::move(slopes);
        }
        if (map->collisionDepth() > 0.f)
        {
            json["collisionDepth"] = jsonNumber(map->collisionDepth());
        }
        return json;
    }

    if (const Terrain* terrain = object.asTerrain())
    {
        json["type"] = "terrain";
        json["resolution"] = terrain->resolution();
        json["mapSize"] = jsonNumber(terrain->mapSize());
        json["maxHeight"] = jsonNumber(terrain->maxHeight());
        json["seed"] = terrain->seed();
        json["noiseScale"] = jsonNumber(terrain->noiseScale());
        json["octaves"] = terrain->octaves();
        json["lacunarity"] = jsonNumber(terrain->lacunarity());
        json["gain"] = jsonNumber(terrain->gain());
        json["uvTiles"] = jsonNumber(terrain->uvTiles());
        json["worldTiling"] = jsonNumber(terrain->worldTiling());
        json["heightDirtStart"] = jsonNumber(terrain->heightDirtStart());
        json["heightRockStart"] = jsonNumber(terrain->heightRockStart());
        json["heightSnowStart"] = jsonNumber(terrain->heightSnowStart());
        json["slopeStart"] = jsonNumber(terrain->slopeStart());
        json["slopeFull"] = jsonNumber(terrain->slopeFull());
        json["triplanarStrength"] = jsonNumber(terrain->triplanarStrength());
        {
            nlohmann::json layers = nlohmann::json::array();
            for (int i = 0; i < Terrain::kLayerCount; ++i)
            {
                layers.push_back(terrain->layerAlbedoId(i));
            }
            json["layerAlbedo"] = std::move(layers);
        }
        if (!terrain->materialId().empty())
        {
            json["material"] = terrain->materialId();
        }
        else if (terrain->material() && terrain->material() != untextured)
        {
            auto materialIt = materialIds.find(terrain->material());
            if (materialIt != materialIds.end())
            {
                json["material"] = materialIt->second;
            }
        }
        if (terrain->layer() != kLayerEnvironment && terrain->layer() != 0)
        {
            json["layer"] = terrain->layer();
        }
        {
            // Written only for a terrain that was sculpted or painted.
            float scale = 0.f;
            const std::string sculpt = terrain->sculptData(scale);
            const std::string paint = terrain->paintData();
            if (!sculpt.empty() || !paint.empty())
            {
                json["editResolution"] = terrain->editResolution();
            }
            if (!sculpt.empty())
            {
                json["sculpt"] = sculpt;
                json["sculptScale"] = scale;
            }
            if (!paint.empty())
            {
                json["paint"] = paint;
            }
        }
        return json;
    }

    if (const Collider* collider = object.asCollider())
    {
        json["type"] = "collider";
        const char* shape = "box";
        if (collider->shape() == ColliderShape::Sphere)
        {
            shape = "sphere";
        }
        else if (collider->shape() == ColliderShape::Capsule)
        {
            shape = "capsule";
        }
        else if (collider->shape() == ColliderShape::HeightField)
        {
            // Samples are not dumped; Terrain save skips HF. Keep the type honest if reached.
            shape = "heightfield";
        }
        else if (collider->shape() == ColliderShape::Mesh)
        {
            shape = "mesh";
        }
        json["shape"] = shape;
        if (collider->shape() == ColliderShape::Mesh && !collider->collisionMeshId().empty())
        {
            json["mesh"] = collider->collisionMeshId();
            if (collider->collisionMeshCoarse())
            {
                json["meshCoarse"] = true;
            }
        }
        json["halfExtents"] = jsonVec3(collider->halfExtents());
        json["radius"] = jsonNumber(collider->radius());
        json["height"] = jsonNumber(collider->height());
        const char* motion = "static";
        if (collider->motionType() == MotionType::Kinematic)
        {
            motion = "kinematic";
        }
        else if (collider->motionType() == MotionType::Dynamic)
        {
            motion = "dynamic";
        }
        json["motion"] = motion;
        json["isTrigger"] = collider->isTrigger();
        json["friction"] = jsonNumber(collider->friction());
        json["restitution"] = jsonNumber(collider->restitution());
        if (collider->hasMassOverride())
        {
            json["mass"] = jsonNumber(collider->massOverride());
        }
        if (collider->ccd())
        {
            json["ccd"] = true;
        }
        if (collider->contactReports())
        {
            json["contactReports"] = true;
        }
        if (collider->lockRotation(0))
        {
            json["lockRotationX"] = true;
        }
        if (collider->lockRotation(1))
        {
            json["lockRotationY"] = true;
        }
        if (collider->lockRotation(2))
        {
            json["lockRotationZ"] = true;
        }
        if (collider->planar())
        {
            json["planar"] = true;
        }
        if (collider->oneWay())
        {
            json["oneWay"] = true;
        }
        if (collider->layer() != kLayerDefault)
        {
            json["layer"] = collider->layer();
        }
        const vector3 center = collider->center();
        if (std::fabs(center.x) > 1.0e-5f || std::fabs(center.y) > 1.0e-5f || std::fabs(center.z) > 1.0e-5f)
        {
            json["center"] = jsonVec3(center);
        }
        const vector3 rotation = collider->eulerDegrees();
        if (std::fabs(rotation.x) > 1.0e-5f || std::fabs(rotation.y) > 1.0e-5f ||
            std::fabs(rotation.z) > 1.0e-5f)
        {
            json["rotation"] = jsonVec3(rotation);
        }
        return json;
    }

    if (const CharacterController* character = object.asCharacterController())
    {
        json["type"] = "character";
        json["radius"] = jsonNumber(character->radius());
        json["height"] = jsonNumber(character->height());
        json["maxSlope"] = jsonNumber(character->maxSlopeDegrees());
        if (character->planar())
        {
            json["planar"] = true;
        }
        if (character->layer() != kLayerCharacters)
        {
            json["layer"] = character->layer();
        }
        return json;
    }


    if (const SoftBody* soft = object.asSoftBody())
    {
        json["type"] = "softBody";
        json["mass"] = jsonNumber(soft->mass());
        json["stiffness"] = jsonNumber(soft->stiffness());
        json["volumeStiffness"] = jsonNumber(soft->volumeStiffness());
        json["damping"] = jsonNumber(soft->damping());
        json["friction"] = jsonNumber(soft->friction());
        json["bounce"] = jsonNumber(soft->bounce());
        json["gravityScale"] = jsonNumber(soft->gravityScale());
        json["resolution"] = soft->resolution();
        json["iterations"] = soft->iterations();
        json["layer"] = soft->layer();
        return json;
    }

    if (const Cloth* cloth = object.asCloth())
    {
        json["type"] = "cloth";
        json["shape"] = cloth->tube() ? "tube" : "sheet";
        if (cloth->tube())
        {
            json["topRadius"] = jsonNumber(cloth->topRadius());
            json["bottomRadius"] = jsonNumber(cloth->bottomRadius());
        }
        else
        {
            json["width"] = jsonNumber(cloth->width());
        }
        json["height"] = jsonNumber(cloth->height());
        json["columns"] = cloth->columns();
        json["rows"] = cloth->rows();
        json["pin"] = clothPinName(cloth->pin());
        json["stiffness"] = jsonNumber(cloth->stiffness());
        json["bendStiffness"] = jsonNumber(cloth->bendStiffness());
        json["damping"] = jsonNumber(cloth->damping());
        json["gravityScale"] = jsonNumber(cloth->gravityScale());
        json["friction"] = jsonNumber(cloth->friction());
        json["thickness"] = jsonNumber(cloth->thickness());
        json["iterations"] = cloth->iterations();
        json["layer"] = cloth->layer();
        json["wind"] = jsonVec3(cloth->wind());
        json["windDrag"] = jsonNumber(cloth->windDrag());
        json["gust"] = jsonNumber(cloth->gust());
        if (!cloth->materialId().empty())
        {
            json["material"] = cloth->materialId();
        }
        return json;
    }

    if (const VirtualGeometry* virtualGeometry = object.asVirtualGeometry())
    {
        json["type"] = "virtualGeometry";
        if (!virtualGeometry->meshId().empty())
        {
            json["mesh"] = virtualGeometry->meshId();
        }
        if (!virtualGeometry->materialIds().empty())
        {
            json["materials"] = virtualGeometry->materialIds();
        }
        json["pixelError"] = jsonNumber(virtualGeometry->pixelError());
        if (!virtualGeometry->castShadows())
        {
            json["castShadows"] = false;
        }
        if (virtualGeometry->dissolve() > 1e-5f)
        {
            json["dissolve"] = jsonNumber(virtualGeometry->dissolve());
        }
        static const char* const kStyles[] = {nullptr, "edge", "chunks", "sweep", "noise"};
        const int style = static_cast<int>(virtualGeometry->dissolveStyle());
        if (style >= 1 && style <= 4)
        {
            json["dissolveStyle"] = kStyles[style];
        }
        if (!nearlyEqual(virtualGeometry->dissolveEdgeColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["dissolveEdge"] = jsonVec3(virtualGeometry->dissolveEdgeColor());
        }
        if (virtualGeometry->highlight() > 1e-5f)
        {
            json["highlight"] = jsonNumber(virtualGeometry->highlight());
        }
        if (!nearlyEqual(virtualGeometry->highlightColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["highlightColor"] = jsonVec3(virtualGeometry->highlightColor());
        }
        if (virtualGeometry->outline())
        {
            json["outline"] = true;
        }
        if (!nearlyEqual(virtualGeometry->outlineColor(), vector3{1.f, 1.f, 1.f}))
        {
            json["outlineColor"] = jsonVec3(virtualGeometry->outlineColor());
        }
        return json;
    }

    if (const Destructible* destructible = object.asDestructible())
    {
        // What it is made of and how it holds, and what has broken, when something has: a
        // scene written while it runs is read as broken as it was.
        json["type"] = "destructible";
        json["source"] = destructible->source() == DestructibleSource::Cut ? "cut" : "pieces";
        if (!destructible->meshId().empty())
        {
            json["mesh"] = destructible->meshId();
        }
        if (!destructible->materialIds().empty())
        {
            json["materials"] = destructible->materialIds();
        }
        if (destructible->source() == DestructibleSource::Cut)
        {
            json["cell"] = jsonVec3(destructible->cell());
        }
        json["blockHealth"] = jsonNumber(destructible->blockHealth());
        json["density"] = jsonNumber(destructible->density());
        json["floorHeight"] = jsonNumber(destructible->floorHeight());
        json["anchorHeight"] = jsonNumber(destructible->anchorHeight());
        json["maxSpan"] = destructible->maxSpan();
        json["destroyedShare"] = jsonNumber(destructible->destroyedShare());
        json["layer"] = destructible->layer();
        json["warning"] = jsonNumber(destructible->warning());
        json["chunkSize"] = jsonNumber(destructible->chunkSize());
        json["chunkLayer"] = destructible->chunkLayer();
        json["fragments"] = destructible->fragments();
        if (!destructible->rubble())
        {
            json["rubble"] = false;
        }
        if (destructible->rubbleSpeed() != 3.f)
        {
            json["rubbleSpeed"] = jsonNumber(destructible->rubbleSpeed());
        }
        if (destructible->shatterSpeed() > 0.f)
        {
            json["shatterSpeed"] = jsonNumber(destructible->shatterSpeed());
        }
        if (destructible->chunkDamage())
        {
            json["chunkDamage"] = true;
        }
        if (!destructible->breakEffect().empty())
        {
            json["breakEffect"] = destructible->breakEffect();
        }
        if (!destructible->collapseEffect().empty())
        {
            json["collapseEffect"] = destructible->collapseEffect();
        }
        if (!destructible->impactEffect().empty())
        {
            json["impactEffect"] = destructible->impactEffect();
        }
        if (destructible->effectSeconds() != 3.f)
        {
            json["effectSeconds"] = jsonNumber(destructible->effectSeconds());
        }
        if (!destructible->insideMaterialId().empty())
        {
            json["insideMaterial"] = destructible->insideMaterialId();
        }
        if (destructible->insideUvScale() != 1.f)
        {
            json["insideUvScale"] = jsonNumber(destructible->insideUvScale());
        }
        if (destructible->smallChunkMass() > 0.f)
        {
            json["smallChunkMass"] = jsonNumber(destructible->smallChunkMass());
            json["smallChunkLayer"] = destructible->smallChunkLayer();
        }
        const std::string broken = destructible->brokenState();
        if (!broken.empty())
        {
            nlohmann::json state = nlohmann::json::parse(broken, nullptr, false);
            if (state.is_object())
            {
                json["broken"] = std::move(state);
            }
        }
        return json;
    }

    if (const MeshInstances* copies = object.asMeshInstances())
    {
        json["type"] = "meshInstances";
        if (!copies->meshId().empty())
        {
            json["mesh"] = copies->meshId();
        }
        if (!copies->materialIds().empty())
        {
            json["materials"] = copies->materialIds();
        }
        json["castShadows"] = copies->castShadows();
        nlohmann::json numbers = nlohmann::json::array();
        for (const MeshInstance& copy : copies->instances())
        {
            const vector3 euler = copy.rotation.toEulerYXZ();
            for (const vector3& part : {copy.position, euler, copy.scale})
            {
                numbers.push_back(jsonNumber(part.x));
                numbers.push_back(jsonNumber(part.y));
                numbers.push_back(jsonNumber(part.z));
            }
        }
        json["instances"] = std::move(numbers);
        return json;
    }

    if (const Navigation* navigation = object.asNavigation())
    {
        json["type"] = "navigation";
        json["size"] = nlohmann::json::array({jsonNumber(navigation->size().x), jsonNumber(navigation->size().y)});
        json["cellSize"] = jsonNumber(navigation->cellSize());
        json["agentRadius"] = jsonNumber(navigation->agentRadius());
        json["agentHeight"] = jsonNumber(navigation->agentHeight());
        json["stepHeight"] = jsonNumber(navigation->stepHeight());
        json["probeUp"] = jsonNumber(navigation->probeUp());
        json["probeDown"] = jsonNumber(navigation->probeDown());
        json["layerMask"] = navigation->layerMask();
        json["bakeOnStart"] = navigation->bakeOnStart();
        if (navigation->plane() == NavPlane::XY)
        {
            json["plane"] = "xy";
        }
        if (navigation->method() == NavMethod::Grid)
        {
            json["method"] = "grid";
        }
        if (navigation->bakeInBackground())
        {
            json["background"] = true;
        }
        return json;
    }

    if (const NavAgent* agent = object.asNavAgent())
    {
        json["type"] = "navAgent";
        json["speed"] = jsonNumber(agent->speed());
        json["stoppingDistance"] = jsonNumber(agent->stoppingDistance());
        json["turnSpeed"] = jsonNumber(agent->turnSpeed());
        json["radius"] = jsonNumber(agent->radius());
        json["avoidance"] = agent->avoidance();
        if (agent->avoidLayers() != kLayerAll)
        {
            json["avoidLayers"] = agent->avoidLayers();
        }
        return json;
    }

    if (const CityBuilder* city = object.asCityBuilder())
    {
        json["type"] = "cityBuilder";
        json["seed"] = city->seed();
        json["randomSeed"] = city->randomSeed();
        json["cellSize"] = jsonNumber(city->cellSize());
        json["width"] = city->gridWidth();
        json["depth"] = city->gridDepth();
        json["avenueEvery"] = city->avenueEvery();
        json["avenueWidth"] = city->avenueWidth();
        json["blockMin"] = city->blockMin();
        json["blockMax"] = city->blockMax();
        json["ringRoad"] = city->ringRoad();
        json["parkChance"] = jsonNumber(city->parkChance());
        json["emptyChance"] = jsonNumber(city->emptyChance());
        json["generateOnStart"] = city->generateOnStart();
        json["stamp"] = city->stamp();
        const std::pair<const char*, const std::string*> roads[6] = {
            {"road", &city->road()},         {"roadStraight", &city->roadStraight()}, {"roadCorner", &city->roadCorner()},
            {"roadTee", &city->roadTee()},   {"roadCross", &city->roadCross()},       {"roadEnd", &city->roadEnd()}};
        for (const auto& road : roads)
        {
            if (!road.second->empty())
            {
                json[road.first] = *road.second;
            }
        }
        nlohmann::json buildings = nlohmann::json::array();
        for (const CityBuildingEntry& entry : city->buildings())
        {
            buildings.push_back({
                {"prefab", entry.prefab},
                {"width", entry.width},
                {"depth", entry.depth},
                {"weight", jsonNumber(entry.weight)},
                {"centerMin", jsonNumber(entry.centerMin)},
                {"centerMax", jsonNumber(entry.centerMax)},
                {"park", entry.park},
                {"heightMin", jsonNumber(entry.heightMin)},
                {"heightMax", jsonNumber(entry.heightMax)},
            });
            if (!entry.district.empty())
            {
                buildings.back()["district"] = entry.district;
            }
        }
        json["buildings"] = std::move(buildings);
        if (city->followTerrain())
        {
            json["followTerrain"] = true;
        }
        if (!city->districts().empty())
        {
            nlohmann::json districts = nlohmann::json::array();
            for (const CityDistrictEntry& entry : city->districts())
            {
                districts.push_back({
                    {"name", entry.name},
                    {"x", jsonNumber(entry.x)},
                    {"z", jsonNumber(entry.z)},
                    {"radius", jsonNumber(entry.radius)},
                });
            }
            json["districts"] = std::move(districts);
        }
        return json;
    }

    if (const DungeonBuilder* builder = object.asDungeonBuilder())
    {
        json["type"] = "dungeonBuilder";
        json["seed"] = builder->seed();
        json["randomSeed"] = builder->randomSeed();
        json["cellSize"] = jsonNumber(builder->cellSize());
        json["roomCount"] = builder->roomCount();
        json["attempts"] = builder->attempts();
        json["generateOnStart"] = builder->generateOnStart();
        if (builder->stamp())
        {
            json["stamp"] = true;
        }
        if (builder->onTilemap())
        {
            const bool caves = builder->model() == DungeonModel::Caves;
            json["model"] = caves ? "caves" : (builder->model() == DungeonModel::Learned ? "learned" : "tiles");
            if (builder->model() == DungeonModel::Learned)
            {
                json["sample"] = builder->sampleName();
                json["walkable"] = builder->walkableTiles();
            }
            json["grid"] = nlohmann::json::array({builder->gridWidth(), builder->gridHeight()});
            json["corridorWidth"] = builder->corridorWidth();
            if (caves)
            {
                json["caveFill"] = jsonNumber(builder->caveFill());
                json["caveSmooth"] = builder->caveSmooth();
            }
            else
            {
                json["roomSize"] = nlohmann::json::array({builder->roomMin(), builder->roomMax()});
                json["loops"] = jsonNumber(builder->loops());
            }
            json["floorTile"] = builder->floorTile();
            json["wallTile"] = builder->wallTile();
            json["wallColliders"] = builder->wallColliders();
            if (builder->wallAuto())
            {
                json["wallAuto"] = true;
            }
            if (!caves && builder->doorTile() >= 0)
            {
                json["doorTile"] = builder->doorTile();
            }
            if (!caves && !builder->corridorDoor().empty())
            {
                json["corridorDoor"] = builder->corridorDoor();
            }
            json["wallThickness"] = jsonNumber(builder->wallThickness());
        }
        if (!builder->startRoom().empty())
        {
            json["startRoom"] = builder->startRoom();
        }
        if (!builder->endRoom().empty())
        {
            json["endRoom"] = builder->endRoom();
        }
        if (builder->model() == DungeonModel::Free)
        {
            json["model"] = "free";
        }
        if (builder->model() == DungeonModel::Pieces)
        {
            json["model"] = "pieces";
            json["pieceGrid"] = nlohmann::json::array({builder->pieceWidth(), builder->pieceHeight()});
            json["edgePrefix"] = builder->edgePrefix();
            json["borderEdge"] = builder->borderEdge();
            json["emptyWeight"] = jsonNumber(builder->emptyWeight());
        }
        if (!builder->doorway().empty())
        {
            json["doorway"] = builder->doorway();
        }
        if (builder->floors() > 1)
        {
            json["floors"] = builder->floors();
            json["floorHeight"] = jsonNumber(builder->floorHeight());
        }
        if (!builder->stairs().empty())
        {
            json["stairs"] = builder->stairs();
        }
        if (builder->instanced())
        {
            json["instanced"] = true;
        }
        if (builder->tiles3d())
        {
            json["tiles3d"] = true;
            if (!builder->floorPrefab().empty())
            {
                json["floorPrefab"] = builder->floorPrefab();
            }
            if (!builder->wallPrefab().empty())
            {
                json["wallPrefab"] = builder->wallPrefab();
            }
        }
        if (builder->shareWalls())
        {
            json["shareWalls"] = true;
            json["wallPrefix"] = builder->wallPrefix();
        }
        if (!builder->doorCap().empty())
        {
            json["doorCap"] = builder->doorCap();
        }
        if (builder->doorPrefix() != "Door")
        {
            json["doorPrefix"] = builder->doorPrefix();
        }
        nlohmann::json rooms = nlohmann::json::array();
        for (const DungeonRoomEntry& room : builder->rooms())
        {
            nlohmann::json entry;
            entry["prefab"] = room.prefab;
            entry["width"] = room.width;
            entry["depth"] = room.depth;
            entry["weight"] = jsonNumber(room.weight);
            rooms.push_back(std::move(entry));
        }
        json["rooms"] = std::move(rooms);
        if (!builder->spawns().empty())
        {
            nlohmann::json spawns = nlohmann::json::array();
            for (const DungeonSpawnRule& rule : builder->spawns())
            {
                nlohmann::json entry;
                entry["prefab"] = rule.prefab;
                entry["point"] = rule.point;
                entry["where"] = rule.where == DungeonSpawnWhere::Start      ? "start"
                                 : rule.where == DungeonSpawnWhere::End      ? "end"
                                 : rule.where == DungeonSpawnWhere::Between  ? "between"
                                 : rule.where == DungeonSpawnWhere::NotStart ? "notStart"
                                                                             : "any";
                entry["minSteps"] = rule.minSteps;
                entry["maxSteps"] = rule.maxSteps;
                entry["chance"] = jsonNumber(rule.chance);
                entry["chanceFar"] = jsonNumber(rule.chanceFar);
                entry["weight"] = jsonNumber(rule.weight);
                entry["max"] = rule.maxCount;
                entry["perRoom"] = rule.perRoom;
                // These fields only when they are not the defaults.
                if (rule.minZone != 0 || rule.maxZone >= 0)
                {
                    entry["minZone"] = rule.minZone;
                    entry["maxZone"] = rule.maxZone;
                }
                if (rule.countMin != 1 || rule.countMax != 1)
                {
                    entry["countMin"] = rule.countMin;
                    entry["countMax"] = rule.countMax;
                    entry["spread"] = jsonNumber(rule.spread);
                }
                if (rule.apart > 0.f)
                {
                    entry["apart"] = jsonNumber(rule.apart);
                }
                if (rule.cost > 0.f)
                {
                    entry["cost"] = jsonNumber(rule.cost);
                }
                spawns.push_back(std::move(entry));
            }
            json["spawns"] = std::move(spawns);
            json["spawnEvery"] = builder->spawnEvery();
            if (builder->spawnBudget() > 0.f)
            {
                json["spawnBudget"] = jsonNumber(builder->spawnBudget());
                json["spawnBudgetFar"] = jsonNumber(builder->spawnBudgetFar());
            }
        }
        if (!builder->locks().empty())
        {
            nlohmann::json locks = nlohmann::json::array();
            for (const DungeonLockEntry& lock : builder->locks())
            {
                locks.push_back({{"key", lock.key}, {"door", lock.door}, {"point", lock.point}});
            }
            json["locks"] = std::move(locks);
        }
        const DungeonPlan& plan = builder->plan();
        if (!plan.rooms.empty())
        {
            nlohmann::json saved;
            saved["seed"] = plan.seed;
            saved["complete"] = plan.complete;
            nlohmann::json rows = nlohmann::json::array();
            nlohmann::json links = nlohmann::json::array();
            for (std::size_t i = 0; i < plan.rooms.size(); ++i)
            {
                const DungeonRoom& room = plan.rooms[i];
                const int role = room.role == DungeonRole::Start ? 1 : (room.role == DungeonRole::End ? 2 : 0);
                rows.push_back(nlohmann::json::array(
                    {room.shape, room.x, room.z, room.turns, room.width, room.depth, role, room.steps, room.zone, room.floor}));
                for (const int other : room.links)
                {
                    // Each pair once.
                    if (other > static_cast<int>(i))
                    {
                        links.push_back(nlohmann::json::array({static_cast<int>(i), other}));
                    }
                }
            }
            nlohmann::json caps = nlohmann::json::array();
            for (const DungeonCap& cap : plan.caps)
            {
                caps.push_back(nlohmann::json::array({cap.x, cap.z, static_cast<int>(cap.side), cap.kind, cap.floor}));
            }
            saved["rooms"] = std::move(rows);
            saved["links"] = std::move(links);
            saved["caps"] = std::move(caps);
            if (!plan.doorways.empty())
            {
                nlohmann::json doorways = nlohmann::json::array();
                for (const DungeonDoorway& way : plan.doorways)
                {
                    doorways.push_back(nlohmann::json::array({way.a, way.b, way.x, way.z, static_cast<int>(way.side), way.kind, way.floor}));
                }
                saved["doorways"] = std::move(doorways);
            }
            if (!plan.rooms.empty() && plan.rooms.front().free)
            {
                nlohmann::json places;
                nlohmann::json roomPlaces = nlohmann::json::array();
                for (const DungeonRoom& room : plan.rooms)
                {
                    roomPlaces.push_back(nlohmann::json::array(
                        {jsonNumber(room.px), jsonNumber(room.pz), jsonNumber(room.yaw), jsonNumber(room.halfX), jsonNumber(room.halfZ)}));
                }
                nlohmann::json capPlaces = nlohmann::json::array();
                for (const DungeonCap& cap : plan.caps)
                {
                    capPlaces.push_back(nlohmann::json::array({jsonNumber(cap.px), jsonNumber(cap.pz), jsonNumber(cap.yaw)}));
                }
                nlohmann::json wayPlaces = nlohmann::json::array();
                for (const DungeonDoorway& way : plan.doorways)
                {
                    wayPlaces.push_back(nlohmann::json::array({jsonNumber(way.px), jsonNumber(way.pz), jsonNumber(way.yaw)}));
                }
                places["rooms"] = std::move(roomPlaces);
                places["caps"] = std::move(capPlaces);
                places["doorways"] = std::move(wayPlaces);
                saved["places"] = std::move(places);
            }
            if (!plan.keyRooms.empty())
            {
                nlohmann::json locked = nlohmann::json::array();
                for (const DungeonLock& lock : plan.locks)
                {
                    locked.push_back(nlohmann::json::array({lock.a, lock.b, lock.key}));
                }
                saved["locks"] = std::move(locked);
                saved["keys"] = plan.keyRooms;
            }
            json["plan"] = std::move(saved);
        }
        return json;
    }

    if (const VideoPlayer* player = object.asVideoPlayer())
    {
        json["type"] = "videoPlayer";
        json["clip"] = player->clip();
        json["loop"] = player->loop();
        json["playOnLoad"] = player->playOnLoad();
        json["volume"] = jsonNumber(player->volume());
        json["muted"] = player->muted();
        json["bus"] = player->bus() == audio::Bus::Music ? "music" : "sfx";
        json["materialSlot"] = player->materialSlot();
        return json;
    }

    if (const CameraScreen* screen = object.asCameraScreen())
    {
        json["type"] = "cameraScreen";
        json["camera"] = screen->camera();
        json["width"] = screen->width();
        json["height"] = screen->height();
        json["every"] = screen->every();
        json["whenVisible"] = screen->whenVisible();
        json["materialSlot"] = screen->materialSlot();
        return json;
    }

    if (const Puppet* puppet = object.asPuppet())
    {
        json["type"] = "puppet";
        json["file"] = puppet->file();
        json["pixelsPerUnit"] = jsonNumber(puppet->pixelsPerUnit());
        json["color"] = jsonVec3(puppet->color());
        json["opacity"] = jsonNumber(puppet->opacity());
        json["flipX"] = puppet->flipX();
        json["sortingOrder"] = puppet->sortingOrder();
        json["lit"] = puppet->lit();
        if (puppet->wrapped())
        {
            json["wrap"] = jsonVec3(puppet->wrap());
        }
        return json;
    }

    if (const ExpressionRig* rig = object.asExpressionRig())
    {
        json["type"] = "expressionRig";
        nlohmann::json parameters = nlohmann::json::array();
        for (int i = 0; i < rig->parameterCount(); ++i)
        {
            const ExpressionParameter& parameter = *rig->parameterAt(i);
            nlohmann::json entry;
            entry["name"] = parameter.name;
            entry["min"] = jsonNumber(parameter.minimum);
            entry["max"] = jsonNumber(parameter.maximum);
            entry["rest"] = jsonNumber(parameter.rest);
            entry["value"] = jsonNumber(parameter.base);
            parameters.push_back(entry);
        }
        json["parameters"] = parameters;
        nlohmann::json expressions = nlohmann::json::array();
        for (const Expression& expression : rig->expressions())
        {
            nlohmann::json item;
            item["name"] = expression.name;
            nlohmann::json entries = nlohmann::json::array();
            for (const ExpressionEntry& entry : expression.entries)
            {
                nlohmann::json made;
                made["parameter"] = entry.parameter;
                made["value"] = jsonNumber(entry.value);
                made["mode"] = entry.mode == ExpressionMode::Add ? "add" : (entry.mode == ExpressionMode::Multiply ? "multiply" : "set");
                entries.push_back(made);
            }
            item["entries"] = entries;
            expressions.push_back(item);
        }
        json["expressions"] = expressions;
        if (rig->alive())
        {
            json["life"] = nlohmann::json::parse(rig->lifeJson(), nullptr, false);
        }
        if (!rig->deformers().empty())
        {
            json["deformers"] = nlohmann::json::parse(rig->deformersJson(), nullptr, false);
        }
        if (!rig->expression().empty())
        {
            json["expression"] = rig->expression();
        }
        return json;
    }

    if (const LiquidSurface* water = object.asLiquidSurface())
    {
        json["type"] = "liquidSurface";
        json["halfX"] = jsonNumber(water->halfX());
        json["halfZ"] = jsonNumber(water->halfZ());
        json["cellSize"] = jsonNumber(water->cellSize());
        json["waveSpeed"] = jsonNumber(water->waveSpeed());
        json["damping"] = jsonNumber(water->damping());
        json["maxWave"] = jsonNumber(water->maxWave());
        json["push"] = jsonNumber(water->push());
        json["color"] = jsonVec3(water->color());
        json["opacity"] = jsonNumber(water->opacity());
        json["refraction"] = jsonNumber(water->refraction());
        json["waveRefraction"] = water->waveRefraction();
        if (water->reflection() > 0.f)
        {
            json["reflection"] = jsonNumber(water->reflection());
        }
        if (water->localLights())
        {
            json["localLights"] = true;
        }
        json["buoyancy"] = water->buoyancy();
        json["density"] = jsonNumber(water->density());
        json["drag"] = jsonNumber(water->drag());
        return json;
    }

    if (const LiquidVolume* liquid = object.asLiquidVolume())
    {
        json["type"] = "liquidVolume";
        json["extents"] = jsonVec3(liquid->extents());
        json["cellSize"] = jsonNumber(liquid->cellSize());
        json["capacity"] = liquid->capacity();
        json["stiffness"] = jsonNumber(liquid->stiffness());
        json["restDensity"] = jsonNumber(liquid->restDensity());
        json["viscosity"] = jsonNumber(liquid->viscosity());
        json["gravityScale"] = jsonNumber(liquid->gravityScale());
        if (liquid->granular())
        {
            json["granular"] = true;
            json["frictionAngle"] = jsonNumber(liquid->frictionAngle());
            json["cohesion"] = jsonNumber(liquid->cohesion());
            if (liquid->castShadows())
            {
                json["castShadows"] = true;
            }
        }
        if (liquid->spread() > 0.f)
        {
            json["spread"] = jsonNumber(liquid->spread());
        }
        json["color"] = jsonVec3(liquid->color());
        json["opacity"] = jsonNumber(liquid->opacity());
        json["refraction"] = jsonNumber(liquid->refraction());
        json["waveRefraction"] = liquid->waveRefraction();
        if (liquid->reflection() > 0.f)
        {
            json["reflection"] = jsonNumber(liquid->reflection());
        }
        if (liquid->localLights())
        {
            json["localLights"] = true;
        }
        json["surfaceLevel"] = jsonNumber(liquid->surfaceLevel());
        json["buoyancy"] = liquid->buoyancy();
        json["density"] = jsonNumber(liquid->density());
        json["drag"] = jsonNumber(liquid->drag());
        if (liquid->drawParticles())
        {
            json["drawParticles"] = true;
        }
        if (!liquid->materialId().empty())
        {
            json["material"] = liquid->materialId();
        }
        nlohmann::json fills = nlohmann::json::array();
        for (const LiquidFill& block : liquid->initialFills())
        {
            nlohmann::json entry;
            entry["center"] = jsonVec3(block.center);
            entry["halfSize"] = jsonVec3(block.halfSize);
            fills.push_back(entry);
        }
        if (!fills.empty())
        {
            json["fill"] = fills;
        }
        return json;
    }

    if (const LiquidEmitter* emitter = object.asLiquidEmitter())
    {
        json["type"] = "liquidEmitter";
        json["rate"] = jsonNumber(emitter->rate());
        json["halfSize"] = jsonVec3(emitter->halfSize());
        json["velocity"] = jsonVec3(emitter->velocity());
        json["drain"] = emitter->drain();
        json["radius"] = jsonNumber(emitter->radius());
        json["active"] = emitter->active();
        return json;
    }

    if (const SwarmSpawner* spawner = object.asSwarmSpawner())
    {
        json["type"] = "swarmSpawner";
        json["rate"] = jsonNumber(spawner->rate());
        json["halfSize"] = jsonVec3(spawner->halfSize());
        json["limit"] = spawner->limit();
        json["active"] = spawner->active();
        return json;
    }

    if (const Swarm* swarm = object.asSwarm())
    {
        json["type"] = "swarm";
        json["extents"] = jsonVec3(swarm->extents());
        json["cellSize"] = jsonNumber(swarm->cellSize());
        json["capacity"] = swarm->capacity();
        if (swarm->totalLimit() > 0)
        {
            json["totalLimit"] = swarm->totalLimit();
        }
        json["agentRadius"] = jsonNumber(swarm->agentRadius());
        json["agentHeight"] = jsonNumber(swarm->agentHeight());
        json["agentSpeed"] = jsonNumber(swarm->agentSpeed());
        json["speedVariation"] = jsonNumber(swarm->speedVariation());
        json["acceleration"] = jsonNumber(swarm->acceleration());
        json["stepHeight"] = jsonNumber(swarm->stepHeight());
        json["climbSpeed"] = jsonNumber(swarm->climbSpeed());
        json["climbCost"] = jsonNumber(swarm->climbCost());
        json["pileSlope"] = jsonNumber(swarm->pileSlope());
        json["agentHealth"] = jsonNumber(swarm->agentHealth());
        json["agentDamage"] = jsonNumber(swarm->agentDamage());
        json["attackReach"] = jsonNumber(swarm->attackReach());
        if (swarm->attackSeconds() > 0.f)
        {
            json["attackSeconds"] = jsonNumber(swarm->attackSeconds());
            json["attackStrike"] = jsonNumber(swarm->attackStrike());
        }
        if (!swarm->attackClip().empty())
        {
            json["attackClip"] = swarm->attackClip();
        }
        json["corpseSeconds"] = jsonNumber(swarm->corpseSeconds());
        if (swarm->ragdolls() > 0)
        {
            json["ragdolls"] = swarm->ragdolls();
        }
        if (!swarm->statusTypes().empty())
        {
            nlohmann::json statuses = nlohmann::json::array();
            for (const SwarmStatusType& type : swarm->statusTypes())
            {
                nlohmann::json entry;
                entry["name"] = type.name;
                entry["speed"] = jsonNumber(type.speed);
                entry["damage"] = jsonNumber(type.damage);
                entry["linger"] = jsonNumber(type.linger);
                if (!type.emitter.empty())
                {
                    entry["emitter"] = type.emitter;
                    entry["rate"] = jsonNumber(type.rate);
                }
                if (type.spread > 0.f)
                {
                    entry["spread"] = jsonNumber(type.spread);
                    entry["spreadSeconds"] = jsonNumber(type.spreadSeconds);
                }
                if (type.attack != 1.f)
                {
                    entry["attack"] = jsonNumber(type.attack);
                }
                if (type.tintAmount > 0.f)
                {
                    entry["tint"] = jsonVec3(type.tint);
                    entry["tintAmount"] = jsonNumber(type.tintAmount);
                }
                statuses.push_back(std::move(entry));
            }
            json["statuses"] = std::move(statuses);
        }
        if (!swarm->navAreas())
        {
            json["navAreas"] = false;
        }
        if (swarm->navMesh())
        {
            json["navMesh"] = true;
        }
        if (swarm->patience() > 0.f)
        {
            json["patience"] = jsonNumber(swarm->patience());
            json["crowdCost"] = jsonNumber(swarm->crowdCost());
            json["overClimbCost"] = jsonNumber(swarm->overClimbCost());
        }
        json["goal"] = jsonVec3(swarm->goal());
        if (!swarm->meshId().empty())
        {
            json["mesh"] = swarm->meshId();
        }
        if (!swarm->walkClip().empty())
        {
            json["walkClip"] = swarm->walkClip();
        }
        if (!swarm->deathClip().empty())
        {
            json["deathClip"] = swarm->deathClip();
        }
        json["poseCount"] = swarm->poseCount();
        json["modelScale"] = jsonNumber(swarm->modelScale());
        json["modelYaw"] = jsonNumber(swarm->modelYaw());
        json["sizeVariation"] = jsonNumber(swarm->sizeVariation());
        json["walkRate"] = jsonNumber(swarm->walkRate());
        json["lodDistance"] = jsonNumber(swarm->lodDistance());
        json["drawDistance"] = jsonNumber(swarm->drawDistance());
        json["castShadows"] = swarm->castShadows();
        // Written only when set: a scene that names none keeps the behaviour it was made with.
        if (swarm->animationDistance() > 0.f)
        {
            json["animationDistance"] = jsonNumber(swarm->animationDistance());
            json["farPoses"] = swarm->farPoses();
        }
        if (swarm->shadowDistance() > 0.f)
        {
            json["shadowDistance"] = jsonNumber(swarm->shadowDistance());
        }
        if (!swarm->materialId().empty())
        {
            json["material"] = swarm->materialId();
        }
        if (!swarm->variants().empty())
        {
            nlohmann::json variants = nlohmann::json::array();
            for (const SwarmVariant& variant : swarm->variants())
            {
                nlohmann::json entry;
                entry["mesh"] = variant.meshId;
                if (!variant.materialId.empty())
                {
                    entry["material"] = variant.materialId;
                }
                variants.push_back(std::move(entry));
            }
            json["variants"] = std::move(variants);
        }
        nlohmann::json spawns = nlohmann::json::array();
        for (const SwarmSpawn& batch : swarm->initialSpawns())
        {
            nlohmann::json entry;
            entry["center"] = jsonVec3(batch.center);
            entry["halfSize"] = jsonVec3(batch.halfSize);
            entry["count"] = batch.count;
            spawns.push_back(entry);
        }
        if (!spawns.empty())
        {
            json["spawn"] = spawns;
        }
        return json;
    }

    if (const SpringBones* springs = object.asSpringBones())
    {
        json["type"] = "springBones";
        json["stiffness"] = jsonNumber(springs->stiffness());
        json["drag"] = jsonNumber(springs->drag());
        json["force"] = jsonVec3(springs->force());
        json["radius"] = jsonNumber(springs->radius());
        json["weight"] = jsonNumber(springs->weight());
        nlohmann::json bones = nlohmann::json::array();
        for (const SpringBoneEntry& entry : springs->bones())
        {
            nlohmann::json item = nlohmann::json::object();
            item["bone"] = entry.bone;
            if (!entry.chain)
            {
                item["chain"] = false;
            }
            if (entry.stiffness >= 0.f)
            {
                item["stiffness"] = jsonNumber(entry.stiffness);
            }
            if (entry.drag >= 0.f)
            {
                item["drag"] = jsonNumber(entry.drag);
            }
            if (entry.radius >= 0.f)
            {
                item["radius"] = jsonNumber(entry.radius);
            }
            if (entry.forceScale != 1.f)
            {
                item["forceScale"] = jsonNumber(entry.forceScale);
            }
            bones.push_back(std::move(item));
        }
        json["bones"] = std::move(bones);
        nlohmann::json colliders = nlohmann::json::array();
        for (const SpringBoneCollider& collider : springs->colliders())
        {
            colliders.push_back(
                {{"bone", collider.bone}, {"offset", jsonVec3(collider.offset)}, {"radius", jsonNumber(collider.radius)}});
        }
        json["colliders"] = std::move(colliders);
        return json;
    }

    if (const TailAnimator* tail = object.asTailAnimator())
    {
        json["type"] = "tailAnimator";
        json["chains"] = writeTailChains(tail->chains());
        const nlohmann::json settings = writeTailAnimatorSettings(tail->settings());
        for (auto it = settings.begin(); it != settings.end(); ++it)
        {
            json[it.key()] = it.value();
        }
        json["colliders"] = writeTailColliders(tail->colliders());
        return json;
    }

    if (const Wind* wind = object.asWind())
    {
        json = writeWindSettings(wind->settings());
        json["type"] = "wind";
        return json;
    }

    if (const Ragdoll* ragdoll = object.asRagdoll())
    {
        json["type"] = "ragdoll";
        json["mass"] = jsonNumber(ragdoll->mass());
        json["friction"] = jsonNumber(ragdoll->friction());
        json["layer"] = ragdoll->layer();
        json["blendTime"] = jsonNumber(ragdoll->blendTime());
        if (ragdoll->selfCollide())
        {
            json["selfCollide"] = true;
        }
        if (ragdoll->active())
        {
            json["active"] = true;
        }
        nlohmann::json bones = nlohmann::json::array();
        for (const RagdollBone& bone : ragdoll->bones())
        {
            nlohmann::json item = {{"bone", bone.bone},
                                   {"radius", jsonNumber(bone.radius)},
                                   {"swing", jsonNumber(bone.swing)},
                                   {"twist", jsonNumber(bone.twist)}};
            if (bone.hinge)
            {
                item["hinge"] = true;
                item["axis"] = jsonVec3(bone.hingeAxis);
                item["min"] = jsonNumber(bone.hingeMin);
                item["max"] = jsonNumber(bone.hingeMax);
            }
            bones.push_back(std::move(item));
        }
        json["bones"] = std::move(bones);
        return json;
    }

    if (const Vehicle* vehicle = object.asVehicle())
    {
        json["type"] = "vehicle";
        json["maxTorque"] = jsonNumber(vehicle->maxTorque());
        json["minRpm"] = jsonNumber(vehicle->minRpm());
        json["maxRpm"] = jsonNumber(vehicle->maxRpm());
        json["automatic"] = vehicle->automatic();
        nlohmann::json ratios = nlohmann::json::array();
        for (const float ratio : vehicle->gearRatios())
        {
            ratios.push_back(jsonNumber(ratio));
        }
        json["gearRatios"] = std::move(ratios);
        json["reverseRatio"] = jsonNumber(vehicle->reverseRatio());
        json["shiftUpRpm"] = jsonNumber(vehicle->shiftUpRpm());
        json["shiftDownRpm"] = jsonNumber(vehicle->shiftDownRpm());
        json["differentialRatio"] = jsonNumber(vehicle->differentialRatio());
        json["limitedSlip"] = jsonNumber(vehicle->limitedSlip());
        json["antiRoll"] = jsonNumber(vehicle->antiRoll());
        json["maxTilt"] = jsonNumber(vehicle->maxTilt());
        json["centerOfMass"] = jsonVec3(vehicle->centerOfMass());
        // Written when it is on.
        if (vehicle->keepInertia())
        {
            json["keepInertia"] = true;
        }
        json["wheelCast"] = Vehicle::wheelCastName(vehicle->wheelCast());
        nlohmann::json wheels = nlohmann::json::array();
        for (const VehicleWheel& wheel : vehicle->wheels())
        {
            nlohmann::json item = nlohmann::json::object();
            if (!wheel.node.empty())
            {
                item["node"] = wheel.node;
            }
            item["position"] = jsonVec3(wheel.position);
            item["radius"] = jsonNumber(wheel.radius);
            item["width"] = jsonNumber(wheel.width);
            item["suspensionUp"] = jsonNumber(wheel.suspensionUp);
            item["suspensionDown"] = jsonNumber(wheel.suspensionDown);
            item["springFrequency"] = jsonNumber(wheel.springFrequency);
            item["springDamping"] = jsonNumber(wheel.springDamping);
            item["steer"] = jsonNumber(wheel.steer);
            item["driven"] = wheel.driven;
            item["brakeTorque"] = jsonNumber(wheel.brakeTorque);
            item["handBrakeTorque"] = jsonNumber(wheel.handBrakeTorque);
            item["grip"] = jsonNumber(wheel.grip);
            wheels.push_back(std::move(item));
        }
        json["wheels"] = std::move(wheels);
        return json;
    }

    if (const Joint* joint = object.asJoint())
    {
        // Only what the kind reads is written.
        const Joint::Kind kind = joint->kind();
        const bool turns = kind == Joint::Kind::Hinge || kind == Joint::Kind::Slider;
        json["type"] = "joint";
        json["kind"] = Joint::kindName(kind);
        if (!joint->other().empty())
        {
            json["other"] = joint->other();
        }
        json["anchor"] = jsonVec3(joint->anchor());
        if (kind == Joint::Kind::Distance)
        {
            json["otherAnchor"] = jsonVec3(joint->otherAnchor());
        }
        if (turns || kind == Joint::Kind::Cone)
        {
            json["axis"] = jsonVec3(joint->axis());
        }
        if (turns || kind == Joint::Kind::Cone || kind == Joint::Kind::Distance)
        {
            json["limits"] = joint->limits();
            json["limitMin"] = jsonNumber(joint->limitMin());
            json["limitMax"] = jsonNumber(joint->limitMax());
        }
        if (kind == Joint::Kind::Cone)
        {
            json["swing"] = jsonNumber(joint->swing());
        }
        if (turns || kind == Joint::Kind::Distance)
        {
            json["springFrequency"] = jsonNumber(joint->springFrequency());
            json["springDamping"] = jsonNumber(joint->springDamping());
        }
        if (turns || kind == Joint::Kind::Cone)
        {
            json["friction"] = jsonNumber(joint->friction());
        }
        if (turns)
        {
            json["motor"] = Joint::motorName(joint->motor());
            json["motorTarget"] = jsonNumber(joint->motorTarget());
            json["motorForce"] = jsonNumber(joint->motorForce());
        }
        if (joint->collide())
        {
            json["collide"] = true;
        }
        if (joint->breakForce() > 0.f)
        {
            json["breakForce"] = jsonNumber(joint->breakForce());
        }
        return json;
    }

    if (const Rope* rope = object.asRope())
    {
        json["type"] = "rope";
        json["length"] = jsonNumber(rope->length());
        json["segments"] = rope->segments();
        json["radius"] = jsonNumber(rope->radius());
        json["sides"] = rope->sides();
        json["end"] = Rope::endName(rope->end());
        if (rope->end() == Rope::End::Point)
        {
            json["endPoint"] = jsonVec3(rope->endPoint());
        }
        if (rope->end() == Rope::End::Node)
        {
            json["endNode"] = rope->endNode();
        }
        json["stiffness"] = jsonNumber(rope->stiffness());
        json["damping"] = jsonNumber(rope->damping());
        json["gravityScale"] = jsonNumber(rope->gravityScale());
        json["friction"] = jsonNumber(rope->friction());
        json["iterations"] = rope->iterations();
        json["layer"] = rope->layer();
        json["wind"] = jsonVec3(rope->wind());
        json["windDrag"] = jsonNumber(rope->windDrag());
        json["gust"] = jsonNumber(rope->gust());
        if (!rope->materialId().empty())
        {
            json["material"] = rope->materialId();
        }
        return json;
    }

    if (const ReactiveFog* fog = object.asReactiveFog())
    {
        json["type"] = "reactiveFog";
        json["extents"] = jsonVec3(fog->extents());
        json["fogHeight"] = jsonNumber(fog->fogHeight());
        json["resolution"] = fog->resolution();
        json["layerCount"] = fog->layerCount();
        json["color"] = jsonVec3(fog->color());
        json["density"] = jsonNumber(fog->density());
        json["refillRate"] = jsonNumber(fog->refillRate());
        json["pushStrength"] = jsonNumber(fog->pushStrength());
        json["swirl"] = jsonNumber(fog->swirl());
        json["damping"] = jsonNumber(fog->damping());
        json["noiseScale"] = jsonNumber(fog->noiseScale());
        json["noiseSpeed"] = jsonNumber(fog->noiseSpeed());
        json["edgeFade"] = jsonNumber(fog->edgeFade());
        json["autoPushers"] = fog->autoPushers();
        return json;
    }

    if (const LineRenderer* line = object.asLineRenderer())
    {
        json["type"] = "line";
        json["loop"] = line->loop();
        json["useWorldSpace"] = line->useWorldSpace();
        json["startWidth"] = jsonNumber(line->startWidth());
        json["endWidth"] = jsonNumber(line->endWidth());
        const vector3& startRgb = line->startColor();
        const vector3& endRgb = line->endColor();
        json["startColor"] = nlohmann::json::array({
            jsonNumber(startRgb.x),
            jsonNumber(startRgb.y),
            jsonNumber(startRgb.z),
            jsonNumber(line->startAlpha())});
        json["endColor"] = nlohmann::json::array({
            jsonNumber(endRgb.x),
            jsonNumber(endRgb.y),
            jsonNumber(endRgb.z),
            jsonNumber(line->endAlpha())});
        nlohmann::json positions = nlohmann::json::array();
        for (const vector3& point : line->positions())
        {
            positions.push_back(jsonVec3(point));
        }
        json["positions"] = std::move(positions);
        return json;
    }

    if (const Animator* animator = object.asAnimator())
    {
        json["type"] = "animator";
        if (!animator->clip().empty())
        {
            json["clip"] = animator->clip();
        }
        json["loop"] = animator->loop();
        json["speed"] = jsonNumber(animator->speed());
        json["playing"] = animator->playing();
        json["time"] = jsonNumber(animator->time());
        if (animator->alwaysAnimate())
        {
            json["alwaysAnimate"] = true;
        }
        return json;
    }

    if (const Sound* sound = object.asSound())
    {
        json["type"] = "sound";
        if (!sound->clip().empty())
        {
            json["clip"] = sound->clip();
        }
        if (!sound->clips().empty())
        {
            nlohmann::json clips = nlohmann::json::array();
            for (const std::string& clip : sound->clips())
            {
                clips.push_back(clip);
            }
            json["clips"] = std::move(clips);
        }
        json["playOnLoad"] = sound->playOnLoad();
        json["loop"] = sound->loop();
        json["playing"] = sound->playing();
        json["volume"] = jsonNumber(sound->volume());
        json["pitch"] = jsonNumber(sound->pitch());
        json["mute"] = sound->mute();
        json["spatial"] = sound->spatial();
        if (sound->bus() == audio::Bus::Music)
        {
            json["bus"] = "music";
        }
        else if (sound->bus() == audio::Bus::Master)
        {
            json["bus"] = "master";
        }
        else
        {
            json["bus"] = "sfx";
        }
        json["refDistance"] = jsonNumber(sound->refDistance());
        json["maxDistance"] = jsonNumber(sound->maxDistance());
        return json;
    }

    logError("Save: unknown node object");
    return nlohmann::json();
}

// A piece that a destructible above it took to draw and to hold itself when it was built
// was switched off by it, not by whoever made the scene: it is written as it was, so the
// scene read again has its pieces to build from.
bool takenByDestructible(const Node& node)
{
    for (const Node* above = node.parent(); above; above = above->parent())
    {
        for (const auto& object : above->objects())
        {
            const Destructible* destructible = object ? object->asDestructible() : nullptr;
            if (destructible && destructible->tookPiece(node))
            {
                return true;
            }
        }
    }
    return false;
}

nlohmann::json writeNode(
    const Node& node,
    const std::unordered_map<const Mesh*, std::string>& meshIds,
    const std::unordered_map<const Material*, std::string>& materialIds,
    const Material* untextured,
    BehaviourSystem* behaviourSystem)
{
    nlohmann::json json = nlohmann::json::object();
    if (!node.name().empty())
    {
        json["name"] = node.name();
    }
    json["position"] = jsonVec3(node.position());
    if (!nearlyEqual(node.eulerDegrees(), vector3{}))
    {
        json["rotation"] = jsonVec3(node.eulerDegrees());
    }
    if (!nearlyEqual(node.scale(), vector3{1.f, 1.f, 1.f}))
    {
        json["scale"] = jsonVec3(node.scale());
    }
    if (!node.active() && !takenByDestructible(node))
    {
        json["active"] = false;
    }
    // A linked instance: Scene::collapsePrefabLinks turns what follows into its differences
    // from the prefab. One that was never built is written as it was read.
    if (!node.prefabLink().empty())
    {
        json["prefab"] = node.prefabLink();
        if (node.prefabPending())
        {
            if (node.prefabOverrides().is_array() && !node.prefabOverrides().empty())
            {
                json["overrides"] = node.prefabOverrides();
            }
            json["_stub"] = true;
            return json;
        }
    }

    if (!node.objects().empty())
    {
        nlohmann::json objects = nlohmann::json::array();
        const Terrain* terrainOnNode = nullptr;
        for (const auto& object : node.objects())
        {
            if (object)
            {
                terrainOnNode = object->asTerrain();
                if (terrainOnNode)
                {
                    break;
                }
            }
        }
        for (const auto& object : node.objects())
        {
            if (!object)
            {
                continue;
            }
            // Terrain owns a runtime mesh GameObject + HeightField collider; params-only JSON.
            if (terrainOnNode)
            {
                if (const GameObject* go = object->asGameObject())
                {
                    if (go->mesh() == terrainOnNode->mesh())
                    {
                        continue;
                    }
                }
                if (const Collider* collider = object->asCollider())
                {
                    if (collider->shape() == ColliderShape::HeightField)
                    {
                        continue;
                    }
                }
            }
            nlohmann::json objectJson = writeNodeObject(*object, meshIds, materialIds, untextured);
            if (objectJson.is_null() || objectJson.empty())
            {
                return nlohmann::json();
            }
            objects.push_back(std::move(objectJson));
        }
        json["objects"] = std::move(objects);
    }


    {
        nlohmann::json behaviours = nlohmann::json::array();
        if (behaviourSystem)
        {
            for (Behaviour* behaviour : behaviourSystem->behavioursForNode(const_cast<Node*>(&node)))
            {
                if (!behaviour)
                {
                    continue;
                }
                // Start from original payload so unknown/extra keys round-trip.
                nlohmann::json entry = behaviour->sourceJson().is_object()
                    ? behaviour->sourceJson()
                    : nlohmann::json::object();
                entry["type"] = behaviour->typeId();
                if (const BehaviourDesc* desc = BehaviourRegistry::instance().find(behaviour->typeId().c_str()))
                {
                    nlohmann::json fields = BehaviourRegistry::writeFields(*behaviour, *desc);
                    for (auto it = fields.begin(); it != fields.end(); ++it)
                    {
                        entry[it.key()] = it.value();
                    }
                }
                behaviours.push_back(std::move(entry));
            }
        }
        for (const auto& unknown : node.unknownBehaviours())
        {
            behaviours.push_back(unknown);
        }
        if (!behaviours.empty())
        {
            json["behaviours"] = std::move(behaviours);
        }
    }

    nlohmann::json children = nlohmann::json::array();
    if (!node.children().empty())
    {
        for (const auto& child : node.children())
        {
            if (!child)
            {
                continue;
            }
            if (Scene* scene = child->scene(); scene && scene->isRuntimeNode(child.get()))
            {
                continue;
            }
            nlohmann::json childJson = writeNode(*child, meshIds, materialIds, untextured, behaviourSystem);
            if (childJson.is_null() || childJson.empty())
            {
                return nlohmann::json();
            }
            children.push_back(std::move(childJson));
        }
        if (!children.empty())
        {
            json["children"] = std::move(children);
        }
    }

    return json;
}

void releaseOwnedTextures(
    RenderSystem& renderSystem,
    std::vector<std::unique_ptr<Material>>& materials,
    std::vector<std::unique_ptr<Texture>>& textures)
{
    renderSystem.waitIdle();
    for (auto& material : materials)
    {
        if (material)
        {
            material->setAlbedo(nullptr);
            material->setNormal(nullptr);
            material->setMetallicMap(nullptr);
            material->setRoughnessMap(nullptr);
            material->setFaceMaskMap(nullptr);
        }
    }
    for (auto& texture : textures)
    {
        renderSystem.forgetTexture(texture.get());
    }
    textures.clear();
}

void releaseGpu(RenderSystem& renderSystem, PendingScene& pending)
{
    releaseOwnedTextures(renderSystem, pending.materials, pending.textures);
}


bool parseSceneKindJson(const nlohmann::json& json, SceneKind& out)
{
    if (!json.contains("kind"))
    {
        out = SceneKind::World3d;
        return true;
    }
    if (!json["kind"].is_string())
    {
        logError("Scene kind must be a string");
        return false;
    }
    std::string error;
    if (!parseSceneKindString(json["kind"].get<std::string>(), out, &error))
    {
        logError("%s", error.c_str());
        return false;
    }
    return true;
}

void rememberMaterialShader(PendingScene& pending, const Material* material)
{
    const auto idIt = pending.materialIds.find(material);
    if (idIt == pending.materialIds.end())
    {
        return;
    }
    for (LoadedAsset& asset : pending.assets)
    {
        if (asset.type == "material" && asset.id == idIt->second)
        {
            asset.shader = material->shader();
        }
    }
}

void stampLegacyEffects(Node& node)
{
    for (const auto& object : node.objects())
    {
        GameObject* mesh = object ? object->asGameObject() : nullptr;
        if (!mesh)
        {
            continue;
        }
        for (Material* material : mesh->materials())
        {
            if (!material)
            {
                continue;
            }
            if (fresnelBaseShader(material->shader().c_str()) && !mesh->fresnel())
            {
                mesh->setFresnel(true);
                mesh->setFresnelColor(material->emissiveColor());
                mesh->setFresnelIntensity(material->emissiveIntensity());
            }
            if (isDecalShader(material->shader().c_str()) && !mesh->decal())
            {
                mesh->setDecal(true);
            }
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            stampLegacyEffects(*child);
        }
    }
}

void migrateLegacyEffects(PendingScene& pending)
{
    if (!pending.root)
    {
        return;
    }
    stampLegacyEffects(*pending.root);
    for (const auto& material : pending.materials)
    {
        if (!material)
        {
            continue;
        }
        if (const char* base = fresnelBaseShader(material->shader().c_str()))
        {
            material->setShader(base);
            material->setEmissiveIntensity(0.f);
            rememberMaterialShader(pending, material.get());
        }
        else if (isDecalShader(material->shader().c_str()))
        {
            material->setShader(visualStyleSurfaceShader(pending.visualStyle));
            rememberMaterialShader(pending, material.get());
        }
    }
}

void collectJsonStrings(const nlohmann::json& json, std::unordered_set<std::string>& out)
{
    if (json.is_string())
    {
        out.insert(json.get<std::string>());
        return;
    }
    if (json.is_array())
    {
        for (const auto& entry : json)
        {
            collectJsonStrings(entry, out);
        }
        return;
    }
    if (json.is_object())
    {
        for (auto it = json.begin(); it != json.end(); ++it)
        {
            collectJsonStrings(it.value(), out);
        }
    }
}

void noteEmptyTerrainMaterial(const nlohmann::json& nodes, std::unordered_set<std::string>& out)
{
    if (!nodes.is_array())
    {
        return;
    }
    for (const auto& node : nodes)
    {
        if (!node.is_object())
        {
            continue;
        }
        if (node.contains("objects") && node["objects"].is_array())
        {
            for (const auto& object : node["objects"])
            {
                if (!object.is_object() || toLower(object.value("type", "")) != "terrain")
                {
                    continue;
                }
                if (object.value("material", "").empty())
                {
                    out.insert("terrain_layered");
                }
            }
        }
        if (node.contains("children"))
        {
            noteEmptyTerrainMaterial(node["children"], out);
        }
    }
}

void collectReferencedAssetIds(const nlohmann::json& json, std::unordered_set<std::string>& out)
{
    if (json.contains("nodes"))
    {
        collectJsonStrings(json["nodes"], out);
        noteEmptyTerrainMaterial(json["nodes"], out);
    }
    if (json.contains("levelScriptFields"))
    {
        collectJsonStrings(json["levelScriptFields"], out);
    }
}

void splitOnDemand(
    const nlohmann::json& nodes,
    const std::unordered_set<std::string>& names,
    bool below,
    const std::function<const nlohmann::json*(const std::string&)>& prefabOf,
    int depth,
    std::unordered_set<std::string>& now,
    std::unordered_set<std::string>& later);

// One node of splitOnDemand, and what hangs from it.
void splitOnDemandNode(
    const nlohmann::json& node,
    const std::unordered_set<std::string>& names,
    bool below,
    const std::function<const nlohmann::json*(const std::string&)>& prefabOf,
    int depth,
    std::unordered_set<std::string>& now,
    std::unordered_set<std::string>& later)
{
    if (!node.is_object())
    {
        return;
    }
    const bool here = below || (node.contains("name") && node["name"].is_string() && names.count(node["name"].get<std::string>()) != 0);
    // A linked instance is only its link in the scene's file: what it draws is in its
    // prefab, which takes the instance's place and name when the scene is built.
    if (prefabOf && depth < 8 && node.contains("prefab") && node["prefab"].is_string())
    {
        if (const nlohmann::json* content = prefabOf(node["prefab"].get<std::string>()))
        {
            nlohmann::json inside = nlohmann::json::array({*content});
            inside[0].erase("name");
            splitOnDemand(inside, names, here, prefabOf, depth + 1, now, later);
        }
    }
    for (auto it = node.begin(); it != node.end(); ++it)
    {
        if (it.key() == "children")
        {
            splitOnDemand(it.value(), names, here, prefabOf, depth, now, later);
        }
        else if (it.key() == "objects" && it.value().is_array())
        {
            for (const auto& object : it.value())
            {
                const bool drawn = here && object.is_object() && toLower(object.value("type", "")) == "mesh";
                collectJsonStrings(object, drawn ? later : now);
            }
        }
        else if (it.key() != "name")
        {
            collectJsonStrings(it.value(), now);
        }
    }
}

// The ids that a scene loaded on demand needs at once, and the ones that only the mesh
// objects below its named nodes draw.
void splitOnDemand(
    const nlohmann::json& nodes,
    const std::unordered_set<std::string>& names,
    bool below,
    const std::function<const nlohmann::json*(const std::string&)>& prefabOf,
    int depth,
    std::unordered_set<std::string>& now,
    std::unordered_set<std::string>& later)
{
    if (!nodes.is_array())
    {
        return;
    }
    for (const auto& node : nodes)
    {
        splitOnDemandNode(node, names, below, prefabOf, depth, now, later);
    }
}

int readPoolCount(const nlohmann::json& object, const char* key)
{
    if (!object.contains(key) || !object[key].is_number())
    {
        return 0;
    }
    double value = 0.0;
    if (object[key].is_number_integer())
    {
        value = static_cast<double>(object[key].get<int>());
    }
    else
    {
        value = object[key].get<double>();
    }
    if (value <= 0.0)
    {
        return 0;
    }
    if (value >= 2147483647.0)
    {
        return 2147483647;
    }
    return static_cast<int>(value);
}

std::vector<ScenePoolDesc> parseScenePools(const nlohmann::json& json)
{
    std::vector<ScenePoolDesc> pools;
    if (!json.contains("pools") || !json["pools"].is_array())
    {
        return pools;
    }
    for (const auto& entry : json["pools"])
    {
        if (!entry.is_object() || !entry.contains("prefab") || !entry["prefab"].is_string())
        {
            continue;
        }
        ScenePoolDesc desc;
        desc.prefab = entry["prefab"].get<std::string>();
        if (desc.prefab.empty())
        {
            continue;
        }
        desc.warm = readPoolCount(entry, "warm");
        desc.limit = readPoolCount(entry, "limit");
        bool replaced = false;
        for (ScenePoolDesc& have : pools)
        {
            if (have.prefab == desc.prefab)
            {
                have.warm = desc.warm;
                have.limit = desc.limit;
                replaced = true;
                break;
            }
        }
        if (!replaced)
        {
            pools.push_back(std::move(desc));
        }
    }
    return pools;
}

bool buildScene(PendingScene& pending, const nlohmann::json& json, const std::filesystem::path& resolved, RenderSystem& renderSystem, float aspect, Scene* scene, BehaviourSystem* behaviourSystem, const BehaviourCreateContext& behaviourCtx)
{
    pending.name = json.value("name", resolved.stem().string());
    if (!parseSceneKindJson(json, pending.kind))
    {
        return false;
    }
    if (pending.kind == SceneKind::Ui)
    {
        logError("Scene::load cannot load kind:ui (%s); use SceneManager", resolved.string().c_str());
        return false;
    }
    pending.visualStyle = visualStyleFromJsonId(json.value("visualStyle", "default"));
    // An absent key is true.
    pending.physicsEnabled = json.value("physicsEnabled", true);
    if (json.contains("virtualGeometryMemory") && json["virtualGeometryMemory"].is_number())
    {
        const double megabytes = json["virtualGeometryMemory"].get<double>();
        pending.virtualMemoryMb = megabytes > 0.0 ? static_cast<std::size_t>(std::min(megabytes, 4096.0) + 0.5) : 0;
    }
    if (json.contains("virtualGeometryMeshOcclusion") && json["virtualGeometryMeshOcclusion"].is_boolean())
    {
        pending.virtualMeshOcclusion = json["virtualGeometryMeshOcclusion"].get<bool>();
    }
    if (json.contains("rubbleSolid") && json["rubbleSolid"].is_boolean())
    {
        pending.rubbleSolid = json["rubbleSolid"].get<bool>();
    }
    if (json.contains("rubbleFloors") && json["rubbleFloors"].is_boolean())
    {
        pending.rubbleFloors = json["rubbleFloors"].get<bool>();
    }
    if (json.contains("rubbleLayer") && json["rubbleLayer"].is_number_unsigned())
    {
        // One layer bit, as a collider's: anything else is the default.
        const std::uint32_t layer = json["rubbleLayer"].get<std::uint32_t>();
        pending.rubbleLayer = layer != 0 && (layer & (layer - 1)) == 0 ? layer : kLayerDefault;
    }
    if (json.contains("levelScript") && json["levelScript"].is_string())
    {
        pending.levelScript = json["levelScript"].get<std::string>();
    }
    if (json.contains("levelScriptFields") && json["levelScriptFields"].is_object())
    {
        pending.levelScriptFields = json["levelScriptFields"];
    }
    pending.scenePools = parseScenePools(json);
    pending.root = std::make_unique<Node>();
    pending.root->setName("mainNode");
    // Pending root must have a Scene pointer so Node dtor can removeForNode on failed load.
    if (scene)
    {
        pending.root->setScene(scene);
    }

    if (json.contains("globalLighting") && json["globalLighting"].is_object())
    {
        readVec3(json["globalLighting"], "ambient", pending.lighting.ambient);
        readSky(json["globalLighting"], pending.lighting.sky);
        readSkyImage(json["globalLighting"], pending.lighting.skyImage);
        readSoftToon(json["globalLighting"], pending.lighting.softToon);
        readWatercolor(json["globalLighting"], pending.lighting.watercolor);
        readPencil(json["globalLighting"], pending.lighting.pencil);
        readComic(json["globalLighting"], pending.lighting.comic);
        readToon(json["globalLighting"], pending.lighting.toon);
        readGrade(json["globalLighting"], pending.lighting.grade);
        readGradeBlend(json["globalLighting"], pending.gradeBlend);
        readFog(json["globalLighting"], pending.lighting.fog);
        readLightShafts(json["globalLighting"], pending.lighting.lightShafts);
        pending.indirectBounces = readIndirectBounces(json["globalLighting"]);
    }
    else if (json.contains("lighting") && json["lighting"].is_object())
    {
        readVec3(json["lighting"], "ambient", pending.lighting.ambient);
    }

    AssetCatalog catalog;
    if (json.contains("assets") && json["assets"].is_array())
    {
        std::unordered_set<std::string> referencedIds;
        const std::unordered_set<std::string>* referencedOnly = nullptr;
        if (scene && scene->loadReferencedAssetsOnly())
        {
            collectReferencedAssetIds(json, referencedIds);
            referencedOnly = &referencedIds;
        }
        if (scene && !scene->onDemandNodes().empty())
        {
            const std::unordered_set<std::string> names(scene->onDemandNodes().begin(), scene->onDemandNodes().end());
            std::unordered_set<std::string> now;
            pending.onDemand = std::make_unique<SceneOnDemand>();
            const std::function<const nlohmann::json*(const std::string&)> prefabOf = [scene](const std::string& id) {
                return scene->prefabJson(id);
            };
            splitOnDemand(
                json.contains("nodes") ? json["nodes"] : nlohmann::json::array(), names, false, prefabOf, 0, now, pending.onDemand->waiting);
            if (json.contains("levelScriptFields"))
            {
                collectJsonStrings(json["levelScriptFields"], now);
            }
            for (const std::string& id : now)
            {
                pending.onDemand->waiting.erase(id);
            }
            // What a linked prefab names is not in the scene's file as a string: with only the
            // referenced assets read, it is referenced all the same.
            if (referencedOnly)
            {
                referencedIds.insert(now.begin(), now.end());
                referencedIds.insert(pending.onDemand->waiting.begin(), pending.onDemand->waiting.end());
            }
            catalog.onDemand = pending.onDemand.get();
        }
        if (!loadAssets(json["assets"], resolved.parent_path(), renderSystem, catalog, pending, referencedOnly))
        {
            return false;
        }
    }

    pending.untexturedMaterial = std::make_unique<Material>();
    pending.untexturedMaterial->setName("untextured");
    pending.untexturedMaterial->setShader("gbuffer");

    if (!json.contains("nodes") || !json["nodes"].is_array())
    {
        logError("Scene %s has no nodes array", resolved.string().c_str());
        return false;
    }

    for (const auto& nodeJson : json["nodes"])
    {
        if (!loadNode(nodeJson, *pending.root, aspect, catalog, pending.untexturedMaterial.get(), behaviourSystem, behaviourCtx))
        {
            return false;
        }
    }

    migrateLegacyEffects(pending);
    return true;
}

} // namespace

bool parseSceneKindString(const std::string& value, SceneKind& out, std::string* error)
{
    if (value == "world3d")
    {
        out = SceneKind::World3d;
        return true;
    }
    if (value == "ui")
    {
        out = SceneKind::Ui;
        return true;
    }
    if (value == "world2d")
    {
        out = SceneKind::World2d;
        return true;
    }
    if (error)
    {
        *error = "unknown scene kind '" + value + "' (expected world3d, world2d, or ui)";
    }
    return false;
}

const char* sceneKindToString(SceneKind kind)
{
    switch (kind)
    {
    case SceneKind::World3d:
        return "world3d";
    case SceneKind::Ui:
        return "ui";
    case SceneKind::World2d:
        return "world2d";
    }
    return "world3d";
}

// How far back along the light the coarse form casts a virtual mesh's shadow, in the most it
// stands out of the mesh (VirtualMeshData::proxyError): at a slant the light meets it sooner.
constexpr float kVirtualCasterPush = 2.f;

// The virtualized meshes a scene read, each once, and the coarse form of each as a mesh.
struct Scene::VirtualMeshes
{
    struct Proxy
    {
        // Whose coarse form it is. Not kept alive by this: an entry whose data went is
        // stale, and so is one whose address another data took.
        std::weak_ptr<const VirtualMeshData> data;
        std::unique_ptr<Mesh> mesh;
    };
    // A coarse form whose data went or was let go. A collider may still be made of it, and
    // the frame being drawn may still hold it: it is freed later (sweepVirtualProxies).
    struct Retired
    {
        std::unique_ptr<Mesh> mesh;
        std::chrono::steady_clock::time_point at;
    };
    // By the mesh's id. Null: looked for, and the mesh has none.
    std::unordered_map<std::string, std::shared_ptr<const VirtualMeshData>> byId;
    std::unordered_map<const VirtualMeshData*, Proxy> proxies;
    // The meshes a collider asked the coarse form of and that have none: said once each.
    std::unordered_set<std::string> noCoarse;
    // The meshes a VirtualGeometry was to draw and that have no virtualized form: said once
    // each, however many nodes draw them.
    std::unordered_set<std::string> noClusters;
    std::vector<Retired> retired;
};

Scene::Scene()
    : m_physics(std::make_unique<PhysicsWorld>())
    , m_root(std::make_unique<Node>())
    , m_catalog(std::make_unique<SaveCatalog>())
    , m_uiDocument(std::make_unique<ui::Document>())
    , m_uiCanvas(std::make_unique<ui::Canvas>())
{
    if (m_root)
    {
        m_root->setScene(this);
    }
    if (m_uiDocument)
    {
        m_uiDocument->name = "scene";
        m_uiDocument->referenceHeight = 720;
    }
}

void Scene::markWorldReady()
{
    if (m_worldReady)
    {
        return;
    }
    m_worldReady = true;
    if (m_behaviourSystem)
    {
        m_behaviourSystem->setWorldReady(true);
    }
}

ui::Document& Scene::uiDocument()
{
    return *m_uiDocument;
}

ui::Canvas& Scene::uiCanvas()
{
    return *m_uiCanvas;
}

void Scene::clearPrefabCatalog()
{
    m_prefabs.clear();
    m_prefabsLoaded = false;
    m_prefabJson.clear();
    m_libraryAssets.clear();
    m_prefabNoise.clear();
    m_prefabMissingSaid.clear();
}

void Scene::invalidateInstantiateLookup()
{
    m_prefabLookupReady = false;
}

void Scene::ensureInstantiateLookup()
{
    if (m_prefabLookupReady)
    {
        return;
    }
    m_prefabMeshes.clear();
    m_prefabMaterials.clear();
    m_prefabLookupReady = true;
    if (!m_catalog)
    {
        return;
    }
    for (const auto& asset : m_catalog->assets)
    {
        if (asset.type == "mesh")
        {
            if (Mesh* found = mesh(asset.id))
            {
                m_prefabMeshes.emplace(asset.id, found);
            }
        }
        else if (asset.type == "material")
        {
            if (Material* found = material(asset.id))
            {
                m_prefabMaterials.emplace(asset.id, found);
            }
        }
    }
}

nlohmann::json readPrefabFile(const std::string& file);

namespace
{

// A tile map's layers as they are written now, in a prefab's file that has them as they were
// once: the name and the flag of a layer under `name` and `hidden` in its entry. A prefab's
// file is compared, as it is, with what its instances write (Scene::collapsePrefabLinks),
// so the keys the loader would read either way have to be the ones that are written.
void renameTilemapLayerKeys(nlohmann::json& value)
{
    if (value.is_object() && value.contains("type") && value["type"].is_string() && value["type"].get<std::string>() == "tilemap" &&
        value.contains("layers") && value["layers"].is_array())
    {
        for (auto& entry : value["layers"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            for (const auto& keys : {std::pair<const char*, const char*>{"name", "layerName"}, {"hidden", "layerHidden"}})
            {
                if (!entry.contains(keys.first))
                {
                    continue;
                }
                if (!entry.contains(keys.second))
                {
                    entry[keys.second] = entry[keys.first];
                }
                entry.erase(keys.first);
            }
        }
    }
    if (value.is_structured())
    {
        for (auto& child : value)
        {
            renameTilemapLayerKeys(child);
        }
    }
}

} // namespace

const nlohmann::json& Scene::cachedPrefabJson(const std::string& file)
{
    const auto found = m_prefabJson.find(file);
    if (found != m_prefabJson.end())
    {
        return found->second;
    }
    nlohmann::json read = readPrefabFile(file);
    renameTilemapLayerKeys(read);
    const auto inserted = m_prefabJson.emplace(file, std::move(read));
    return inserted.first->second;
}

void Scene::ensurePrefabsLoaded()
{
    if (m_prefabsLoaded)
    {
        return;
    }
    m_prefabsLoaded = true;

    auto addBuiltinPause = [this]() {
        for (const PrefabRecord& record : m_prefabs)
        {
            if (record.id == "pause")
            {
                return;
            }
        }
        const std::filesystem::path file = builtinPauseDocument();
        if (file.empty())
        {
            return;
        }
        PrefabRecord record;
        record.id = "pause";
        record.file = pathToUtf8(file);
        logInfo("Prefab catalog: using built-in pause menu %s", record.file.c_str());
        m_prefabs.push_back(std::move(record));
    };

    const auto path = contentDir() / "project.json";
    mh::JsonFile file(path);
    if (!file)
    {
        logError("Prefab catalog: could not open %s", pathToUtf8(path).c_str());
        addBuiltinPause();
        return;
    }
    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        logError("Prefab catalog: %s", ex.what());
        addBuiltinPause();
        return;
    }
    if (!json.contains("assets") || !json["assets"].is_array())
    {
        addBuiltinPause();
        return;
    }
    for (const auto& asset : json["assets"])
    {
        if (!asset.is_object() || !asset.contains("type") || !asset["type"].is_string())
        {
            continue;
        }
        const std::string type = asset["type"].get<std::string>();
        if ((type == "mesh" || type == "material") && asset.contains("id") && asset["id"].is_string())
        {
            // What a linked instance may need that its scene does not list (addLibraryAssets).
            const std::string id = asset["id"].get<std::string>();
            if (type == "material")
            {
                m_libraryAssets[id] = asset;
            }
            else if (asset.contains("file") && asset["file"].is_string() && !asset["file"].get<std::string>().empty())
            {
                m_libraryAssets[id] = nlohmann::json{{"id", id}, {"type", "mesh"}, {"file", asset["file"]}};
            }
            // A model imported in pieces (a character with a skeleton): each piece is a mesh
            // under its own id, and that id is what a scene and a prefab name.
            if (type == "mesh" && asset.contains("parts") && asset["parts"].is_array())
            {
                for (const auto& part : asset["parts"])
                {
                    if (!part.is_object() || !part.contains("meshId") || !part["meshId"].is_string() ||
                        !part.contains("meshFile") || !part["meshFile"].is_string())
                    {
                        continue;
                    }
                    const std::string partId = part["meshId"].get<std::string>();
                    if (!partId.empty() && !part["meshFile"].get<std::string>().empty())
                    {
                        // An entry of the library's own under that id comes first.
                        m_libraryAssets.emplace(partId, nlohmann::json{{"id", partId}, {"type", "mesh"}, {"file", part["meshFile"]}});
                    }
                }
            }
            continue;
        }
        if (type != "prefab")
        {
            continue;
        }
        if (!asset.contains("id") || !asset["id"].is_string() || !asset.contains("file") ||
            !asset["file"].is_string())
        {
            continue;
        }
        PrefabRecord record;
        record.id = asset["id"].get<std::string>();
        record.file = asset["file"].get<std::string>();
        if (!record.id.empty() && !record.file.empty())
        {
            m_prefabs.push_back(std::move(record));
        }
    }
    addBuiltinPause();
}

bool Scene::prefabIsUi(const nlohmann::json& json) const
{
    if (!json.is_object())
    {
        return false;
    }
    if (json.contains("kind") && json["kind"].is_string() && json["kind"].get<std::string>() == "ui")
    {
        return true;
    }
    const bool widgets = json.contains("widgets") && json["widgets"].is_array();
    const bool objects = json.contains("objects") && json["objects"].is_array();
    return widgets && !objects;
}

const Scene::PrefabRecord* Scene::findPrefab(const std::string& prefabId) const
{
    for (const PrefabRecord& record : m_prefabs)
    {
        if (record.id == prefabId)
        {
            return &record;
        }
    }
    return nullptr;
}

nlohmann::json readPrefabFile(const std::string& file)
{
    const auto path = resolveResourcePath(file);
    mh::JsonFile stream(path);
    if (!stream)
    {
        logError("Prefab file not found: %s", path.string().c_str());
        return {};
    }
    nlohmann::json json;
    try
    {
        stream >> json;
    }
    catch (const std::exception& ex)
    {
        logError("Prefab JSON %s: %s", path.string().c_str(), ex.what());
        return {};
    }
    return json;
}

Node* Scene::instantiate(const std::string& prefabId, Node* parent, const vector3& position, bool active)
{
    ensurePrefabsLoaded();
    const PrefabRecord* record = findPrefab(prefabId);
    if (!record)
    {
        logError("Prefab '%s' was not found", prefabId.c_str());
        return nullptr;
    }
    const nlohmann::json& json = cachedPrefabJson(record->file);
    if (!json.is_object())
    {
        return nullptr;
    }
    if (prefabIsUi(json))
    {
        logError("Prefab '%s' is a UI prefab", prefabId.c_str());
        return nullptr;
    }
    Node* owner = parent ? parent : m_root.get();
    nlohmann::json copy = json;
    copy["active"] = active;
    return instantiatePrefab(owner, copy, 16.f / 9.f, &position, nullptr);
}

ui::Widget* Scene::instantiate(
    const std::string& prefabId,
    ui::Widget* parent,
    const vector2& position,
    bool active)
{
    ensurePrefabsLoaded();
    const PrefabRecord* record = findPrefab(prefabId);
    if (!record || !m_uiDocument || !m_uiCanvas || !m_renderSystem)
    {
        logError("Prefab '%s' could not be instantiated", prefabId.c_str());
        return nullptr;
    }
    const nlohmann::json& json = cachedPrefabJson(record->file);
    if (!json.is_object() || !prefabIsUi(json))
    {
        logError("Prefab '%s' is not a UI prefab", prefabId.c_str());
        return nullptr;
    }
    std::string error;
    const std::size_t before = m_uiDocument->runtimeWidgets.size();
    ui::Widget* created = ui::instantiateUiPrefab(
        *m_uiDocument,
        *m_uiCanvas,
        resolveResourcePath(record->file),
        position.x,
        position.y,
        m_uiActions,
        *m_renderSystem,
        error);
    if (!created)
    {
        logError("Prefab '%s': %s", prefabId.c_str(), error.c_str());
        return nullptr;
    }
    auto& runtime = m_uiDocument->runtimeWidgets;
    for (std::size_t i = before; i < runtime.size(); ++i)
    {
        ui::Widget* widget = runtime[i].get();
        if (!widget)
        {
            continue;
        }
        if (parent && !widget->parent())
        {
            widget->setParent(parent);
            // Its offsets were worked out against the canvas, and a child is held to its
            // parent: worked out again against the parent, from where the widget is, so the
            // parent's next pass over its children leaves it there.
            if (widget->anchor != ui::Anchor::None)
            {
                widget->deriveAnchorOffsets(parent->w, parent->h);
            }
        }
        if (!active)
        {
            widget->visible = false;
        }
    }
    return created;
}

Scene::~Scene()
{
    m_events.clear();
    if (m_physics)
    {
        m_physics->reset();
    }

    // removeChild returns the subtree to the caller but leaves Scene* set.
    // Those nodes can outlive this destructor. Clear behaviours and the
    // back-pointer first, or ~Node calls into a freed scene.
    std::vector<Node*> detached;
    detached.reserve(m_liveNodes.size());
    for (const auto& entry : m_liveNodes)
    {
        Node* node = entry.first;
        if (!node || node == m_root.get())
        {
            continue;
        }
        bool underRoot = false;
        for (const Node* current = node; current; current = current->parent())
        {
            if (current == m_root.get())
            {
                underRoot = true;
                break;
            }
        }
        if (!underRoot)
        {
            detached.push_back(node);
        }
    }
    if (m_behaviourSystem)
    {
        for (Node* node : detached)
        {
            m_behaviourSystem->removeForNode(node);
        }
    }
    for (Node* node : detached)
    {
        if (node->scene() == this)
        {
            node->setScene(nullptr);
        }
    }

    m_root.reset();
}

bool Scene::requestCapture(Camera* camera)
{
    if (!camera || m_captureStage != CaptureStage::None)
    {
        return false;
    }
    ensureFrameLists();
    const std::vector<Camera*>& all = m_lists.cameras;
    if (std::find(all.begin(), all.end(), camera) == all.end())
    {
        return false;
    }
    m_captureCamera = camera;
    m_captureStage = CaptureStage::Asked;
    return true;
}

Scene::CaptureState Scene::captureState() const
{
    switch (m_captureStage)
    {
    case CaptureStage::None:
        return CaptureState::None;
    case CaptureStage::Ready:
        return CaptureState::Ready;
    case CaptureStage::Failed:
        return CaptureState::Failed;
    default:
        return CaptureState::Pending;
    }
}

bool Scene::takeCapture(Image& out)
{
    out = Image{};
    if (m_captureStage == CaptureStage::Failed)
    {
        m_captureStage = CaptureStage::None;
        return false;
    }
    if (m_captureStage != CaptureStage::Ready)
    {
        return false;
    }
    out = std::move(m_captureImage);
    m_captureImage = Image{};
    m_captureStage = CaptureStage::None;
    return !out.empty();
}

bool Scene::beginCaptureDraw()
{
    if (m_captureStage != CaptureStage::Asked)
    {
        return false;
    }
    // The camera may have gone with its node since it was asked for.
    ensureFrameLists();
    const std::vector<Camera*>& all = m_lists.cameras;
    if (std::find(all.begin(), all.end(), m_captureCamera) == all.end())
    {
        m_captureCamera = nullptr;
        m_captureStage = CaptureStage::Failed;
        return false;
    }
    m_captureStage = CaptureStage::Drawing;
    return true;
}

void Scene::endCaptureDraw()
{
    if (m_captureStage == CaptureStage::Drawing)
    {
        m_captureStage = CaptureStage::Awaited;
    }
    m_captureCamera = nullptr;
}

void Scene::finishCapture(Image&& image)
{
    if (m_captureStage != CaptureStage::Awaited && m_captureStage != CaptureStage::Drawing &&
        m_captureStage != CaptureStage::Asked)
    {
        return;
    }
    m_captureCamera = nullptr;
    if (image.empty())
    {
        m_captureImage = Image{};
        m_captureStage = CaptureStage::Failed;
        return;
    }
    m_captureImage = std::move(image);
    m_captureStage = CaptureStage::Ready;
}

Camera* Scene::camera() const
{
    ensureFrameLists();
    const std::vector<Camera*>& all = m_lists.cameras;
    // The frame of a capture is drawn from the camera it asked for.
    if (m_captureStage == CaptureStage::Drawing && m_captureCamera)
    {
        return m_captureCamera;
    }
    // And the frame of a CameraScreen from its own.
    if (m_screenCamera)
    {
        return m_screenCamera;
    }
    if (m_mainCamera)
    {
        for (Camera* camera : all)
        {
            if (camera == m_mainCamera && camera->enabled())
            {
                return camera;
            }
        }
    }
    Camera* best = nullptr;
    for (Camera* camera : all)
    {
        if (!camera || !camera->enabled())
        {
            continue;
        }
        if (!best || camera->priority() < best->priority())
        {
            best = camera;
        }
    }
    return best;
}

std::vector<Camera*> Scene::cameras() const
{
    ensureFrameLists();
    return m_lists.cameras;
}

void Scene::setMainCamera(Camera* camera)
{
    m_mainCamera = camera;
}

namespace
{

// name when no child of parent has it, else the first of "name 2", "name 3" and so on that
// none has. False when all of them up to 9999 are taken: name is left as it came. One pass
// over the children, so it stays fast with thousands of siblings of one name.
bool freeChildName(const Node& parent, std::string& name)
{
    bool taken = false;
    // numbers[i]: a child is called "name i".
    std::vector<bool> numbers;
    const std::string prefix = name + " ";
    for (const auto& child : parent.children())
    {
        if (!child)
        {
            continue;
        }
        const std::string& other = child->name();
        if (other == name)
        {
            taken = true;
            continue;
        }
        // "name " and then a number as std::to_string writes it: digits, no leading zero.
        const std::size_t digits = other.size() > prefix.size() ? other.size() - prefix.size() : 0;
        if (digits == 0 || digits > 4 || other.compare(0, prefix.size(), prefix) != 0 || other[prefix.size()] == '0')
        {
            continue;
        }
        std::size_t number = 0;
        bool valid = true;
        for (std::size_t at = prefix.size(); at < other.size(); ++at)
        {
            valid = valid && other[at] >= '0' && other[at] <= '9';
            number = number * 10 + static_cast<std::size_t>(other[at] - '0');
        }
        if (valid)
        {
            if (numbers.size() <= number)
            {
                numbers.resize(number + 1, false);
            }
            numbers[number] = true;
        }
    }
    if (!taken)
    {
        return true;
    }
    for (std::size_t i = 2; i < 10000; ++i)
    {
        if (i >= numbers.size() || !numbers[i])
        {
            name = prefix + std::to_string(i);
            return true;
        }
    }
    return false;
}

} // namespace

Node* Scene::createEmptyNode(Node* parent, std::string name)
{
    if (!m_root)
    {
        return nullptr;
    }
    if (!parent)
    {
        parent = m_root.get();
    }
    if (name.empty())
    {
        name = "Node";
    }

    freeChildName(*parent, name);

    auto node = std::make_unique<Node>();
    node->setName(std::move(name));
    return parent->addChild(std::move(node));
}

Node* Scene::createMeshNode(Node* parent, std::string name)
{
    if (!m_catalog)
    {
        return nullptr;
    }

    std::string meshId;
    std::string materialId;
    for (const auto& asset : m_catalog->assets)
    {
        if (meshId.empty() && asset.type == "mesh")
        {
            meshId = asset.id;
        }
        if (materialId.empty() && asset.type == "material")
        {
            materialId = asset.id;
        }
    }
    return createMeshNode(parent, std::move(name), meshId, materialId);
}

bool Scene::meshObjectIds(const GameObject& object, std::string& meshId, std::vector<std::string>& materialIds) const
{
    meshId.clear();
    materialIds.clear();
    if (!m_catalog)
    {
        return false;
    }
    const auto mesh = m_catalog->meshIds.find(object.mesh());
    if (mesh == m_catalog->meshIds.end())
    {
        return false;
    }
    for (const Material* material : object.materials())
    {
        if (!material || material == m_untexturedMaterial.get())
        {
            continue;
        }
        const auto found = m_catalog->materialIds.find(material);
        if (found == m_catalog->materialIds.end())
        {
            return false;
        }
        materialIds.push_back(found->second);
    }
    meshId = mesh->second;
    return true;
}

nlohmann::json Scene::exportNode(const Node& node) const
{
    if (!m_catalog)
    {
        return nlohmann::json();
    }
    nlohmann::json json =
        writeNode(node, m_catalog->meshIds, m_catalog->materialIds, m_untexturedMaterial.get(), m_behaviourSystem);
    collapsePrefabLinks(json, false);
    return json;
}

nlohmann::json Scene::exportNodeWhole(const Node& node) const
{
    if (!m_catalog)
    {
        return nlohmann::json();
    }
    nlohmann::json json =
        writeNode(node, m_catalog->meshIds, m_catalog->materialIds, m_untexturedMaterial.get(), m_behaviourSystem);
    collapsePrefabLinks(json, true);
    return json;
}

namespace
{

// The keys of an instance's own node a scene file keeps beside the link.
bool prefabRootKey(const std::string& key)
{
    return key == "name" || key == "position" || key == "rotation" || key == "scale" || key == "active" || key == "prefab" ||
           key == "overrides" || key == "_stub" || key == "_filled";
}

bool sameJsonValue(const nlohmann::json& a, const nlohmann::json& b)
{
    if (a.is_number() && b.is_number())
    {
        const double x = a.get<double>();
        const double y = b.get<double>();
        return std::fabs(x - y) <= 1.0e-5 * std::max({1.0, std::fabs(x), std::fabs(y)});
    }
    if (a.type() != b.type())
    {
        return false;
    }
    if (a.is_object())
    {
        if (a.size() != b.size())
        {
            return false;
        }
        for (auto it = a.begin(); it != a.end(); ++it)
        {
            if (!b.contains(it.key()) || !sameJsonValue(it.value(), b[it.key()]))
            {
                return false;
            }
        }
        return true;
    }
    if (a.is_array())
    {
        if (a.size() != b.size())
        {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i)
        {
            if (!sameJsonValue(a[i], b[i]))
            {
                return false;
            }
        }
        return true;
    }
    return a == b;
}

// Two differences from a prefab that say the same: the same place, and the same value put
// there or the same thing taken out.
bool samePrefabOp(const nlohmann::json& a, const nlohmann::json& b)
{
    if (!a.is_object() || !b.is_object() || a.value("path", "") != b.value("path", ""))
    {
        return false;
    }
    const bool removeA = a.value("remove", false);
    if (removeA != b.value("remove", false))
    {
        return false;
    }
    return removeA || (a.contains("value") && b.contains("value") && sameJsonValue(a["value"], b["value"]));
}

bool plainList(const nlohmann::json& list)
{
    for (const auto& entry : list)
    {
        if (entry.is_structured())
        {
            return false;
        }
    }
    return true;
}

// Two entries at one place of a list that are different things: an object of another type,
// a child of another name. One takes the other's place whole.
bool sameKindOfThing(const nlohmann::json& a, const nlohmann::json& b)
{
    if (!a.is_object() || !b.is_object())
    {
        return a.is_object() == b.is_object();
    }
    for (const char* key : {"type", "name"})
    {
        if (a.contains(key) != b.contains(key) || (a.contains(key) && a[key] != b[key]))
        {
            return false;
        }
    }
    return true;
}

void diffPrefabJson(
    const nlohmann::json& base, const nlohmann::json& now, const nlohmann::json::json_pointer& at, bool root, nlohmann::json& ops)
{
    if (!root && sameJsonValue(base, now))
    {
        return;
    }
    if (base.is_object() && now.is_object())
    {
        // A list with nothing in it is not written (writeNode leaves out the children, the
        // objects and the behaviours a node has none of). One that is on one side only is
        // compared with an empty one: what was added to it or taken from it is kept entry by
        // entry, as between two lists, so what the prefab gives that list later still
        // reaches the instance.
        static const nlohmann::json none = nlohmann::json::array();
        const auto listOfThings = [](const nlohmann::json& value) {
            return value.is_array() && !value.empty() && !plainList(value);
        };
        for (auto it = now.begin(); it != now.end(); ++it)
        {
            if (root && prefabRootKey(it.key()))
            {
                continue;
            }
            if (base.contains(it.key()))
            {
                diffPrefabJson(base[it.key()], it.value(), at / it.key(), false, ops);
            }
            else if (listOfThings(it.value()))
            {
                diffPrefabJson(none, it.value(), at / it.key(), false, ops);
            }
            else
            {
                ops.push_back({{"path", (at / it.key()).to_string()}, {"value", it.value()}});
            }
        }
        for (auto it = base.begin(); it != base.end(); ++it)
        {
            if ((root && prefabRootKey(it.key())) || now.contains(it.key()))
            {
                continue;
            }
            if (listOfThings(it.value()))
            {
                diffPrefabJson(it.value(), none, at / it.key(), false, ops);
            }
            else
            {
                ops.push_back({{"path", (at / it.key()).to_string()}, {"remove", true}});
            }
        }
        return;
    }
    if (base.is_array() && now.is_array() && !(plainList(base) && plainList(now)))
    {
        const std::size_t shared = std::min(base.size(), now.size());
        for (std::size_t i = 0; i < shared; ++i)
        {
            if (!sameKindOfThing(base[i], now[i]))
            {
                ops.push_back({{"path", (at / i).to_string()}, {"value", now[i]}});
            }
            else
            {
                diffPrefabJson(base[i], now[i], at / i, false, ops);
            }
        }
        // What the instance has more goes at the end, wherever the end is by then: the
        // prefab may have grown since.
        for (std::size_t i = shared; i < now.size(); ++i)
        {
            ops.push_back({{"path", (at / std::string("-")).to_string()}, {"value", now[i]}});
        }
        for (std::size_t i = base.size(); i > shared; --i)
        {
            ops.push_back({{"path", (at / (i - 1)).to_string()}, {"remove", true}});
        }
        return;
    }
    ops.push_back({{"path", at.to_string()}, {"value", now}});
}

} // namespace

nlohmann::json prefabOverrides(const nlohmann::json& prefab, const nlohmann::json& instance)
{
    nlohmann::json ops = nlohmann::json::array();
    if (prefab.is_object() && instance.is_object())
    {
        diffPrefabJson(prefab, instance, nlohmann::json::json_pointer(), true, ops);
    }
    return ops;
}

// The overrides of an instance that was saved when a tile map's layers were written with
// `name` and `hidden` (renameTilemapLayerKeys), for a prefab whose keys have been renamed:
// a path into a layer's entry names the key as it is written now, and so does a value that
// is an entry, a list of them or a whole tile map. Without it a change of a layer's name or
// of whether it is drawn would find nothing to change, and the next save would lose it.
nlohmann::json renamedTilemapOverrides(const nlohmann::json& overrides, const nlohmann::json& prefab)
{
    nlohmann::json out = overrides;
    if (!out.is_array() || !prefab.is_object())
    {
        return out;
    }
    const auto tilemapAt = [&prefab](const nlohmann::json::json_pointer& at) {
        if (!prefab.contains(at))
        {
            return false;
        }
        const nlohmann::json& found = prefab[at];
        return found.is_object() && found.contains("type") && found["type"].is_string() && found["type"].get<std::string>() == "tilemap";
    };
    const auto renameEntry = [](nlohmann::json& entry) {
        if (!entry.is_object())
        {
            return;
        }
        for (const auto& keys : {std::pair<const char*, const char*>{"name", "layerName"}, {"hidden", "layerHidden"}})
        {
            if (!entry.contains(keys.first))
            {
                continue;
            }
            if (!entry.contains(keys.second))
            {
                entry[keys.second] = entry[keys.first];
            }
            entry.erase(keys.first);
        }
    };
    for (auto& op : out)
    {
        if (!op.is_object() || !op.contains("path") || !op["path"].is_string())
        {
            continue;
        }
        const bool valued = op.contains("value");
        // A whole tile map, or something that holds one.
        if (valued)
        {
            renameTilemapLayerKeys(op["value"]);
        }
        try
        {
            const nlohmann::json::json_pointer at(op["path"].get<std::string>());
            if (at.empty())
            {
                continue;
            }
            const nlohmann::json::json_pointer above = at.parent_pointer();
            // .../<tile map>/layers: the list of entries.
            if (at.back() == "layers" && tilemapAt(above))
            {
                if (valued && op["value"].is_array())
                {
                    for (auto& entry : op["value"])
                    {
                        renameEntry(entry);
                    }
                }
                continue;
            }
            if (above.empty())
            {
                continue;
            }
            // .../<tile map>/layers/<n>: one entry.
            if (above.back() == "layers" && tilemapAt(above.parent_pointer()))
            {
                if (valued)
                {
                    renameEntry(op["value"]);
                }
                continue;
            }
            // .../<tile map>/layers/<n>/<key>.
            const nlohmann::json::json_pointer list = above.parent_pointer();
            if (list.empty() || list.back() != "layers" || !tilemapAt(list.parent_pointer()))
            {
                continue;
            }
            const std::string key = at.back();
            if (key == "name" || key == "hidden")
            {
                op["path"] = (above / std::string(key == "name" ? "layerName" : "layerHidden")).to_string();
            }
        }
        catch (const std::exception&)
        {
            // A path that is no path is left to applyPrefabOverrides, which skips it.
        }
    }
    return out;
}

void applyPrefabOverrides(nlohmann::json& node, const nlohmann::json& overrides)
{
    if (!overrides.is_array() || !node.is_object())
    {
        return;
    }
    for (const auto& op : overrides)
    {
        if (!op.is_object() || !op.contains("path") || !op["path"].is_string())
        {
            continue;
        }
        const bool remove = op.value("remove", false);
        if (!remove && !op.contains("value"))
        {
            continue;
        }
        try
        {
            const nlohmann::json::json_pointer at(op["path"].get<std::string>());
            // Never the node itself, and nothing a scene file keeps beside the link.
            if (at.empty() || (at.parent_pointer().empty() && prefabRootKey(at.back())))
            {
                continue;
            }
            if (!node.contains(at.parent_pointer()))
            {
                // An entry added to a list the prefab has none of (its file leaves an empty
                // list out) makes that list. Anything else here is a change to something the
                // prefab has lost.
                const nlohmann::json::json_pointer list = at.parent_pointer();
                if (remove || at.back() != "-" || list.empty() || !node.contains(list.parent_pointer()) ||
                    !node[list.parent_pointer()].is_object())
                {
                    continue;
                }
                node[list.parent_pointer()][list.back()] = nlohmann::json::array();
            }
            nlohmann::json& holder = node[at.parent_pointer()];
            const std::string last = at.back();
            if (holder.is_object())
            {
                if (remove)
                {
                    holder.erase(last);
                }
                else
                {
                    holder[last] = op["value"];
                }
            }
            else if (holder.is_array() && last == "-")
            {
                if (!remove)
                {
                    holder.push_back(op["value"]);
                }
            }
            else if (holder.is_array() && !last.empty() && last.find_first_not_of("0123456789") == std::string::npos && last.size() < 9)
            {
                const std::size_t index = static_cast<std::size_t>(std::stoul(last));
                if (remove)
                {
                    if (index < holder.size())
                    {
                        holder.erase(index);
                    }
                }
                else if (index < holder.size())
                {
                    holder[index] = op["value"];
                }
                else if (index == holder.size())
                {
                    holder.push_back(op["value"]);
                }
            }
        }
        catch (const std::exception&)
        {
            // A path that is not a pointer: left out.
        }
    }
}

void Scene::collapsePrefabLinks(nlohmann::json& nodeJson, bool whole) const
{
    if (!nodeJson.is_object())
    {
        return;
    }
    // The deepest first: a prefab that holds an instance of another keeps that one as a link
    // in its own file, and so must what is compared with it.
    if (nodeJson.contains("children") && nodeJson["children"].is_array())
    {
        for (auto& child : nodeJson["children"])
        {
            collapsePrefabLinks(child, false);
        }
    }
    if (nodeJson.contains("_stub"))
    {
        // Never built: as it was read.
        nodeJson.erase("_stub");
        return;
    }
    if (!nodeJson.contains("prefab") || !nodeJson["prefab"].is_string())
    {
        return;
    }
    if (whole)
    {
        nodeJson.erase("prefab");
        return;
    }
    const std::string id = nodeJson["prefab"].get<std::string>();
    // Reading a prefab's file fills a cache: nothing of the scene changes.
    const nlohmann::json* base = const_cast<Scene*>(this)->prefabJson(id);
    if (!base)
    {
        // Said once for each prefab: an editor writes its nodes every frame.
        if (const_cast<Scene*>(this)->m_prefabMissingSaid.insert(id).second)
        {
            logError(
                "Node '%s' is linked to the prefab '%s', which is not in the project: it is written as a node of its own",
                nodeJson.value("name", "").c_str(),
                id.c_str());
        }
        nodeJson.erase("prefab");
        return;
    }
    nlohmann::json stub = nlohmann::json::object();
    for (const char* key : {"name", "position", "rotation", "scale", "active"})
    {
        if (nodeJson.contains(key))
        {
            stub[key] = nodeJson[key];
        }
    }
    stub["prefab"] = id;
    nlohmann::json ops = prefabOverrides(*base, nodeJson);
    // Less what any instance of the prefab differs from its file in: that was not changed here.
    const PrefabRecord* record = ops.empty() ? nullptr : findPrefab(id);
    if (record)
    {
        const auto& noise = const_cast<Scene*>(this)->prefabNoise(record->file, *base);
        nlohmann::json own = nlohmann::json::array();
        for (auto& op : ops)
        {
            bool everyInstance = false;
            const auto same = noise.equal_range(op.value("path", ""));
            for (auto it = same.first; it != same.second && !everyInstance; ++it)
            {
                everyInstance = samePrefabOp(op, it->second);
            }
            if (!everyInstance)
            {
                own.push_back(std::move(op));
            }
        }
        ops = std::move(own);
    }
    if (!ops.empty())
    {
        stub["overrides"] = std::move(ops);
    }
    nodeJson = std::move(stub);
}

const std::unordered_multimap<std::string, nlohmann::json>& Scene::prefabNoise(const std::string& file, const nlohmann::json& base)
{
    const auto known = m_prefabNoise.find(file);
    if (known != m_prefabNoise.end())
    {
        return known->second;
    }
    // A prefab's file and an instance nobody touched are not written alike: the file may be
    // older than a field a behaviour has now, or written by hand with less in it. A copy of
    // the prefab is built aside to see how it is written: under a node that is in no scene,
    // so nothing of this one hears of it, and with behaviours of its own that never start.
    // The linked instances inside it stay as their links.
    std::unordered_multimap<std::string, nlohmann::json>& noise = m_prefabNoise[file];
    if (!m_catalog || !base.is_object())
    {
        return noise;
    }
    addLibraryAssets(base);
    if (m_loadReferencedAssetsOnly)
    {
        std::unordered_set<std::string> names;
        collectJsonStrings(base, names);
        for (const std::string& id : names)
        {
            realizeAsset(id, m_renderSystem);
        }
    }
    ensureInstantiateLookup();
    AssetCatalog catalog;
    catalog.meshes = m_prefabMeshes;
    catalog.materials = m_prefabMaterials;
    catalog.coarseMesh = [this](const std::string& meshId) { return colliderMesh(meshId, true); };

    nlohmann::json written;
    {
        Node holder;
        BehaviourSystem aside;
        const bool deferred = BehaviourSystem::exchangeDeferNodeStarts(true);
        Node* made = nullptr;
        try
        {
            made = loadNode(
                base,
                holder,
                16.f / 9.f,
                catalog,
                m_untexturedMaterial.get(),
                m_behaviourSystem ? &aside : nullptr,
                m_behaviourCreateContext);
        }
        catch (const std::exception&)
        {
            made = nullptr;
        }
        BehaviourSystem::exchangeDeferNodeStarts(deferred);
        if (made)
        {
            written = writeNode(*made, m_catalog->meshIds, m_catalog->materialIds, m_untexturedMaterial.get(), &aside);
        }
    }
    if (!written.is_object())
    {
        // It could not be built here: every difference counts as a change, as before.
        return noise;
    }
    collapsePrefabLinks(written, false);
    for (auto& op : prefabOverrides(base, written))
    {
        const std::string path = op.value("path", "");
        noise.emplace(path, std::move(op));
    }
    return noise;
}

void Scene::addLibraryAssets(const nlohmann::json& json)
{
    ensurePrefabsLoaded();
    if (m_libraryAssets.empty() || !m_catalog)
    {
        return;
    }
    std::unordered_set<std::string> named;
    collectJsonStrings(json, named);
    // In order, so a scene saved afterwards lists them the same way every time.
    std::vector<std::string> ids;
    for (const std::string& id : named)
    {
        if (m_libraryAssets.count(id) != 0 && !hasAsset(id))
        {
            ids.push_back(id);
        }
    }
    std::sort(ids.begin(), ids.end());
    for (const std::string& id : ids)
    {
        const nlohmann::json& entry = m_libraryAssets[id];
        bool added = false;
        if (entry.value("type", "") == "mesh")
        {
            added = addMeshAsset(id, std::filesystem::path(entry.value("file", "")));
        }
        else
        {
            // Listed as on disk, then read as a scene reads the material of its own file.
            SaveCatalog::Asset record;
            record.id = id;
            record.type = "material";
            record.resident = false;
            record.source = entry;
            m_catalog->assets.push_back(std::move(record));
            added = realizeAsset(id, m_renderSystem);
            if (!added && !m_catalog->assets.empty() && m_catalog->assets.back().id == id)
            {
                m_catalog->assets.pop_back();
            }
        }
        if (added)
        {
            logInfo("Scene: '%s' is named by a linked prefab and was added from the project's library", id.c_str());
        }
        else
        {
            logError("Scene: '%s' is named by a linked prefab and could not be read from the project's library", id.c_str());
        }
    }
}

namespace
{

void collectPendingPrefabs(Node& node, std::vector<Node*>& out)
{
    if (node.prefabPending())
    {
        out.push_back(&node);
        return;
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            collectPendingPrefabs(*child, out);
        }
    }
}

void collectLinkedTo(Node& node, const std::string& prefabId, std::vector<Node*>& out)
{
    if (node.prefabLink() == prefabId && !node.prefabPending())
    {
        out.push_back(&node);
        return;
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            collectLinkedTo(*child, prefabId, out);
        }
    }
}

std::size_t childIndex(const Node& parent, const Node* child)
{
    for (std::size_t i = 0; i < parent.children().size(); ++i)
    {
        if (parent.children()[i].get() == child)
        {
            return i;
        }
    }
    return parent.children().size();
}

} // namespace

int Scene::expandPrefabLinks(Node& under)
{
    std::vector<Node*> pending;
    collectPendingPrefabs(under, pending);
    int built = 0;
    for (Node* stub : pending)
    {
        Node* made = fillPrefabInstance(stub);
        built += made && !made->prefabPending() ? 1 : 0;
    }
    return built;
}

Node* Scene::fillPrefabInstance(Node* stub)
{
    if (!stub || !stub->prefabPending() || !stub->parent() || !m_catalog)
    {
        return stub;
    }
    const std::string id = stub->prefabLink();
    if (m_prefabDepth >= 8)
    {
        logError("Node '%s': the prefab '%s' holds itself; the node is left empty", stub->name().c_str(), id.c_str());
        return stub;
    }
    const nlohmann::json* base = prefabJson(id);
    if (!base)
    {
        logError("Node '%s': its prefab '%s' is not in the project; the node is left empty", stub->name().c_str(), id.c_str());
        return stub;
    }
    nlohmann::json content = *base;
    applyPrefabOverrides(content, renamedTilemapOverrides(stub->prefabOverrides(), content));
    for (const char* key : {"name", "position", "rotation", "scale", "active"})
    {
        content.erase(key);
    }
    if (!stub->name().empty())
    {
        content["name"] = stub->name();
    }
    content["position"] = jsonVec3(stub->position());
    content["rotation"] = jsonVec3(stub->eulerDegrees());
    content["scale"] = jsonVec3(stub->scale());
    content["active"] = stub->active();
    content["prefab"] = id;
    content["_filled"] = true;
    // What the prefab names now and the scene was never told of.
    const std::size_t listed = m_catalog->assets.size();
    addLibraryAssets(content);
    bool waits = false;
    for (const Node* above = stub; m_onDemand && above && !waits; above = above->parent())
    {
        waits = std::find(m_onDemandNodes.begin(), m_onDemandNodes.end(), above->name()) != m_onDemandNodes.end();
    }
    if (waits && m_catalog->assets.size() != listed)
    {
        // Only what the scene's file lists can be left on disk: the file was read before
        // this prefab was.
        logWarn(
            "Scene: the prefab '%s' names %zu assets that the scene's file does not list; in a scene loaded on demand they are "
            "read whole. Saving the scene lists them.",
            id.c_str(),
            m_catalog->assets.size() - listed);
    }

    Node* parent = stub->parent();
    const std::size_t index = childIndex(*parent, stub);
    // Its behaviours start once it is whole and in its place: started as each node is read,
    // one would find its children missing and the empty node still there under its name.
    const bool deferred = BehaviourSystem::exchangeDeferNodeStarts(true);
    ++m_prefabDepth;
    Node* made = instantiatePrefabNamed(parent, content, 16.f / 9.f, nullptr, nullptr, false);
    --m_prefabDepth;
    BehaviourSystem::exchangeDeferNodeStarts(deferred);
    if (!made)
    {
        logError("Node '%s': the prefab '%s' could not be built; the node is left empty", stub->name().c_str(), id.c_str());
        return stub;
    }
    // The empty node goes, and the one made of the prefab takes its place among its siblings.
    destroyNode(stub);
    parent->moveChild(made, index);
    // Unless what called this holds the starts back itself: a scene being loaded starts
    // every behaviour once all of it is there, and a prefab inside a prefab waits for the outer one.
    if (!deferred && m_behaviourSystem)
    {
        std::vector<std::pair<Node*, std::uint32_t>> built;
        const std::function<void(Node&)> list = [&](Node& node) {
            built.emplace_back(&node, node.generation());
            for (const auto& child : node.children())
            {
                if (child)
                {
                    list(*child);
                }
            }
        };
        list(*made);
        const std::uint32_t generation = made->generation();
        for (const auto& entry : built)
        {
            // A behaviour that starts may destroy a node of the instance, or all of it.
            if (isLive(entry.first, entry.second))
            {
                m_behaviourSystem->startNode(entry.first);
            }
        }
        if (!isLive(made, generation))
        {
            return nullptr;
        }
    }
    return made;
}

Node* Scene::revertPrefabInstance(Node* node)
{
    if (!node || node->prefabLink().empty() || !node->parent() || !prefabJson(node->prefabLink()))
    {
        return nullptr;
    }
    nlohmann::json stub = exportNode(*node);
    if (!stub.is_object() || !stub.contains("prefab"))
    {
        return nullptr;
    }
    stub.erase("overrides");
    Node* parent = node->parent();
    const std::size_t index = childIndex(*parent, node);
    Node* fresh = instantiatePrefabNamed(parent, stub, 16.f / 9.f, nullptr, nullptr, false);
    if (!fresh || fresh->prefabPending())
    {
        if (fresh)
        {
            destroyNode(fresh);
        }
        return nullptr;
    }
    destroyNode(node);
    parent->moveChild(fresh, index);
    return fresh;
}

int Scene::prefabOverrideCount(const Node& node) const
{
    if (node.prefabLink().empty())
    {
        return 0;
    }
    if (node.prefabPending())
    {
        return node.prefabOverrides().is_array() ? static_cast<int>(node.prefabOverrides().size()) : 0;
    }
    const nlohmann::json stub = exportNode(node);
    return stub.is_object() && stub.contains("overrides") && stub["overrides"].is_array() ? static_cast<int>(stub["overrides"].size()) : 0;
}

int Scene::refreshPrefabInstances(const std::string& prefabId, const std::function<void(Node* old, Node* fresh)>& replaced)
{
    if (!m_root || prefabId.empty())
    {
        return 0;
    }
    std::vector<Node*> linked;
    collectLinkedTo(*m_root, prefabId, linked);
    if (linked.empty())
    {
        return 0;
    }
    // What each had changed, against the prefab as it was read before its file was written.
    std::vector<nlohmann::json> kept;
    kept.reserve(linked.size());
    for (Node* node : linked)
    {
        kept.push_back(exportNode(*node));
    }
    ensurePrefabsLoaded();
    if (const PrefabRecord* record = findPrefab(prefabId))
    {
        m_prefabNoise.erase(record->file);
        m_prefabJson.erase(record->file);
    }
    int built = 0;
    for (std::size_t i = 0; i < linked.size(); ++i)
    {
        Node* old = linked[i];
        Node* parent = old->parent();
        if (!parent || !kept[i].is_object() || !kept[i].contains("prefab"))
        {
            continue;
        }
        const std::size_t index = childIndex(*parent, old);
        // Beside the old one, under a name of its own for a moment, then in its place.
        Node* fresh = instantiatePrefabNamed(parent, kept[i], 16.f / 9.f, nullptr, nullptr, false);
        if (!fresh || fresh->prefabPending())
        {
            if (fresh)
            {
                destroyNode(fresh);
            }
            continue;
        }
        if (replaced)
        {
            replaced(old, fresh);
        }
        destroyNode(old);
        parent->moveChild(fresh, index);
        ++built;
    }
    return built;
}

namespace
{

bool parentBasisInvertible(const Matrix4& world)
{
    const vector3 x{world.m[0], world.m[1], world.m[2]};
    const vector3 y{world.m[4], world.m[5], world.m[6]};
    const vector3 z{world.m[8], world.m[9], world.m[10]};
    const float sx = x.length();
    const float sy = y.length();
    const float sz = z.length();
    if (sx <= 1.0e-8f || sy <= 1.0e-8f || sz <= 1.0e-8f)
    {
        return false;
    }
    return dot(x / sx, cross(y / sy, z / sz)) > 0.f;
}

bool decomposePose(const Matrix4& world, vector3& outPos, quaternion& outRot)
{
    const vector3 x{world.m[0], world.m[1], world.m[2]};
    const vector3 y{world.m[4], world.m[5], world.m[6]};
    const vector3 z{world.m[8], world.m[9], world.m[10]};
    const float sx = x.length();
    const float sy = y.length();
    const float sz = z.length();
    if (sx <= 1.0e-8f || sy <= 1.0e-8f || sz <= 1.0e-8f)
    {
        return false;
    }
    const vector3 nx = x / sx;
    const vector3 ny = y / sy;
    const vector3 nz = z / sz;
    if (dot(nx, cross(ny, nz)) <= 0.f)
    {
        return false;
    }
    Matrix4 rotation = Matrix4::identity();
    rotation.m[0] = nx.x;
    rotation.m[1] = nx.y;
    rotation.m[2] = nx.z;
    rotation.m[4] = ny.x;
    rotation.m[5] = ny.y;
    rotation.m[6] = ny.z;
    rotation.m[8] = nz.x;
    rotation.m[9] = nz.y;
    rotation.m[10] = nz.z;
    outPos = {world.m[12], world.m[13], world.m[14]};
    outRot = quaternion::fromMatrix(rotation);
    return true;
}

std::string uniqueChildName(const Node& parent, std::string name)
{
    return freeChildName(parent, name) ? name : name + " x";
}

void applyPrefabWorldPose(Node& created, const vector3* worldPosition, const vector3* worldEulerDegrees)
{
    if (!worldPosition && !worldEulerDegrees)
    {
        return;
    }
    vector3 worldPos;
    quaternion worldRot;
    if (!decomposePose(created.worldMatrix(), worldPos, worldRot))
    {
        logError("Prefab world pose left unchanged; node basis is not invertible");
        return;
    }
    if (worldPosition)
    {
        worldPos = *worldPosition;
    }
    if (worldEulerDegrees)
    {
        worldRot = quaternion::fromEulerYXZ(*worldEulerDegrees);
    }
    const Matrix4 world = Matrix4::translation(worldPos) * worldRot.toMatrix();
    const bool parentOk = !created.parent() || parentBasisInvertible(created.parent()->worldMatrix());
    const Matrix4 local = (created.parent() && parentOk) ? created.parent()->worldMatrix().inverse() * world : world;
    vector3 localPos;
    quaternion localRot;
    if (!parentOk || !decomposePose(local, localPos, localRot))
    {
        logError("Prefab world pose left unchanged; parent basis is not invertible");
        return;
    }
    created.setPosition(localPos);
    created.setRotation(localRot);
}

void restartPooledEmitters(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (ParticleEmitter* emitter = object ? object->asParticleEmitter() : nullptr)
        {
            emitter->restart();
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            restartPooledEmitters(*child);
        }
    }
}

void rollbackAppendedChildren(Scene& scene, Node& parent, std::size_t before)
{
    while (parent.children().size() > before)
    {
        Node* extra = parent.children().back().get();
        if (!scene.destroyNode(extra))
        {
            break;
        }
    }
}

// Starts the behaviours of the nodes of something just built, whose starts were held
// back while it was. False when one of them destroyed it as it started.
bool startBuiltNodes(Scene& scene, BehaviourSystem& behaviours, Node* made)
{
    std::vector<std::pair<Node*, std::uint32_t>> built;
    const std::function<void(Node&)> list = [&](Node& node) {
        built.emplace_back(&node, node.generation());
        for (const auto& child : node.children())
        {
            if (child)
            {
                list(*child);
            }
        }
    };
    list(*made);
    const std::uint32_t generation = made->generation();
    for (const auto& entry : built)
    {
        // A behaviour that starts may destroy a node of what was built, or all of it.
        if (scene.isLive(entry.first, entry.second))
        {
            behaviours.startNode(entry.first);
        }
    }
    return scene.isLive(made, generation);
}

} // namespace

Node* Scene::instantiatePrefab(
    Node* parent,
    const nlohmann::json& nodeJson,
    float aspect,
    const vector3* worldPosition,
    const vector3* worldEulerDegrees)
{
    return instantiatePrefabNamed(parent, nodeJson, aspect, worldPosition, worldEulerDegrees, true);
}

Node* Scene::instantiatePrefabNamed(
    Node* parent,
    const nlohmann::json& nodeJson,
    float aspect,
    const vector3* worldPosition,
    const vector3* worldEulerDegrees,
    bool uniqueName)
{
    if (!parent || !m_catalog || !nodeJson.is_object())
    {
        return nullptr;
    }

    nlohmann::json copy = nodeJson;
    if (uniqueName && copy.contains("name") && copy["name"].is_string())
    {
        const std::string name = copy["name"].get<std::string>();
        if (!name.empty())
        {
            copy["name"] = uniqueChildName(*parent, name);
        }
    }
    // In a scene loaded on demand: a mesh object made at or below one of its named nodes
    // waits like the rest of what hangs from them, and one made anywhere else has what it
    // draws brought once it is made, counted like any other. What something that is not a
    // mesh object names (a collider made of the mesh, a particle emitter that draws with the
    // material) is read now, to stay: nothing brings it for them.
    const auto named = [this](const std::string& name) {
        return std::find(m_onDemandNodes.begin(), m_onDemandNodes.end(), name) != m_onDemandNodes.end();
    };
    bool below = false;
    // The ids that only the mesh objects of what is being made name.
    std::unordered_set<std::string> drawnOnly;
    if (m_onDemand)
    {
        below = copy.contains("name") && copy["name"].is_string() && named(copy["name"].get<std::string>());
        for (const Node* above = parent; above && !below; above = above->parent())
        {
            below = named(above->name());
        }
        // The linked instances inside it are built after it, each through here.
        std::unordered_set<std::string> now;
        splitOnDemandNode(nodeJson, {}, true, {}, 0, now, drawnOnly);
        for (const std::string& id : now)
        {
            drawnOnly.erase(id);
            if (m_onDemand->waiting.count(id) == 0)
            {
                continue;
            }
            if (m_onDemand->meshes.count(id) != 0)
            {
                realizeAsset(id, m_renderSystem);
            }
            else
            {
                keepOnDemandMaterial(id);
            }
        }
    }

    if (m_loadReferencedAssetsOnly)
    {
        std::unordered_set<std::string> names;
        collectJsonStrings(nodeJson, names);
        for (const std::string& id : names)
        {
            // It stays on disk until bringMeshes asks for it: it waits already, or it was
            // left there because no node named it and waits from now on.
            if (drawnOnly.count(id) != 0 && (m_onDemand->meshes.count(id) != 0 || (below && waitAsset(id))))
            {
                continue;
            }
            realizeAsset(id, m_renderSystem);
        }
    }

    ensureInstantiateLookup();
    AssetCatalog catalog;
    catalog.onDemand = m_onDemand.get();
    catalog.meshes = m_prefabMeshes;
    catalog.materials = m_prefabMaterials;
    catalog.coarseMesh = [this](const std::string& meshId) { return colliderMesh(meshId, true); };

    // In a scene loaded on demand, what is made away from the named nodes has what it draws
    // brought once it is made (below). Its behaviours start after that, when a mesh object
    // of it has its mesh, and not as each node is read.
    struct HoldStarts
    {
        bool held = false;
        bool before = false;
        explicit HoldStarts(bool hold)
            : held(hold)
        {
            if (held)
            {
                before = BehaviourSystem::exchangeDeferNodeStarts(true);
            }
        }
        ~HoldStarts() { release(); }
        void release()
        {
            if (held)
            {
                BehaviourSystem::exchangeDeferNodeStarts(before);
                held = false;
            }
        }
    } holdStarts(m_onDemand != nullptr && !below);
    // Unless what called this holds the starts back itself.
    const bool startAfter = holdStarts.held && !holdStarts.before;

    const std::size_t before = parent->children().size();
    Node* created = nullptr;
    try
    {
        created = loadNode(
            copy,
            *parent,
            aspect,
            catalog,
            m_untexturedMaterial.get(),
            m_behaviourSystem,
            m_behaviourCreateContext);
    }
    catch (const std::exception& ex)
    {
        logError("Prefab instantiate failed: %s", ex.what());
        created = nullptr;
    }
    if (!created)
    {
        // The mesh objects of what was being built take their entries with them as they
        // are destroyed (forgetOnDemandObject).
        rollbackAppendedChildren(*this, *parent, before);
        return nullptr;
    }

    applyPrefabWorldPose(*created, worldPosition, worldEulerDegrees);
    // What was made may be a linked instance, or hold some: built from their prefabs now.
    if (created->prefabPending())
    {
        created = fillPrefabInstance(created);
    }
    else
    {
        expandPrefabLinks(*created);
    }
    if (m_onDemand && created && !below)
    {
        // Not under a named node, and it draws something that waits (a material it shares
        // with a piece that does): it is not left without it.
        std::vector<GameObject*> wanted;
        const std::function<void(Node&)> gather = [&](Node& node) {
            if (&node != created && named(node.name()))
            {
                return;
            }
            for (const auto& object : node.objects())
            {
                GameObject* drawn = object ? object->asGameObject() : nullptr;
                if (drawn && m_onDemand->objects.count(drawn) != 0)
                {
                    wanted.push_back(drawn);
                }
            }
            for (const auto& child : node.children())
            {
                if (child)
                {
                    gather(*child);
                }
            }
        };
        gather(*created);
        if (!wanted.empty() && m_renderSystem)
        {
            bringMeshes(wanted, *m_renderSystem);
        }
        else if (!wanted.empty())
        {
            logError("Scene: '%s' draws what the scene left on disk, and there is no renderer to read it with", created->name().c_str());
        }
    }
    holdStarts.release();
    if (startAfter && created && m_behaviourSystem && !startBuiltNodes(*this, *m_behaviourSystem, created))
    {
        return nullptr;
    }
    return created;
}

Node* Scene::createMeshNode(Node* parent, std::string name, const std::string& meshId, const std::string& materialId)
{
    if (!m_catalog || meshId.empty())
    {
        logError("Cannot create mesh node: missing mesh id");
        return nullptr;
    }

    Mesh* mesh = nullptr;
    for (const auto& entry : m_catalog->meshIds)
    {
        if (entry.second == meshId)
        {
            mesh = const_cast<Mesh*>(entry.first);
            break;
        }
    }
    if (!mesh)
    {
        logError("Cannot create mesh node: unknown mesh '%s'", meshId.c_str());
        return nullptr;
    }

    Node* node = createEmptyNode(parent, name.empty() ? "Mesh" : std::move(name));
    if (!node)
    {
        return nullptr;
    }

    Material* material = nullptr;
    if (!materialId.empty())
    {
        for (const auto& entry : m_catalog->materialIds)
        {
            if (entry.second == materialId)
            {
                material = const_cast<Material*>(entry.first);
                break;
            }
        }
    }
    if (!material)
    {
        material = m_untexturedMaterial.get();
    }

    auto gameObject = std::make_unique<GameObject>();
    gameObject->setMesh(mesh);
    gameObject->addMaterial(material);
    node->attach(std::move(gameObject));
    return node;
}

bool Scene::hasAsset(const std::string& id) const
{
    if (!m_catalog || id.empty())
    {
        return false;
    }
    for (const auto& asset : m_catalog->assets)
    {
        if (asset.id == id)
        {
            return true;
        }
    }
    return false;
}

std::vector<std::string> Scene::meshAssetIds() const
{
    std::vector<std::string> ids;
    if (!m_catalog)
    {
        return ids;
    }
    for (const auto& asset : m_catalog->assets)
    {
        if (asset.type == "mesh")
        {
            ids.push_back(asset.id);
        }
    }
    return ids;
}

std::vector<std::string> Scene::materialAssetIds() const
{
    std::vector<std::string> ids;
    if (!m_catalog)
    {
        return ids;
    }
    for (const auto& asset : m_catalog->assets)
    {
        if (asset.type == "material")
        {
            ids.push_back(asset.id);
        }
    }
    return ids;
}

std::string Scene::idOf(const Mesh* mesh) const
{
    if (!m_catalog || !mesh)
    {
        return {};
    }
    auto it = m_catalog->meshIds.find(mesh);
    return (it != m_catalog->meshIds.end()) ? it->second : std::string{};
}

std::string Scene::idOf(const Material* material) const
{
    if (!m_catalog || !material || material == m_untexturedMaterial.get())
    {
        return {};
    }
    auto it = m_catalog->materialIds.find(material);
    return (it != m_catalog->materialIds.end()) ? it->second : std::string{};
}

Mesh* Scene::mesh(const std::string& id) const
{
    if (!m_catalog || id.empty())
    {
        return nullptr;
    }
    // Emitters ask by id every frame. The cached pointer is trusted only while the catalog
    // still maps it to this id.
    const auto cached = m_meshById.find(id);
    if (cached != m_meshById.end())
    {
        const auto live = m_catalog->meshIds.find(cached->second);
        if (live != m_catalog->meshIds.end() && live->second == id)
        {
            return const_cast<Mesh*>(cached->second);
        }
        m_meshById.erase(cached);
    }
    for (const auto& entry : m_catalog->meshIds)
    {
        if (entry.second == id)
        {
            m_meshById[id] = entry.first;
            return const_cast<Mesh*>(entry.first);
        }
    }
    return nullptr;
}

Material* Scene::material(const std::string& id) const
{
    if (!m_catalog || id.empty())
    {
        return nullptr;
    }
    const auto cached = m_materialById.find(id);
    if (cached != m_materialById.end())
    {
        const auto live = m_catalog->materialIds.find(cached->second);
        if (live != m_catalog->materialIds.end() && live->second == id)
        {
            return const_cast<Material*>(cached->second);
        }
        m_materialById.erase(cached);
    }
    for (const auto& entry : m_catalog->materialIds)
    {
        if (entry.second == id)
        {
            m_materialById[id] = entry.first;
            return const_cast<Material*>(entry.first);
        }
    }
    return nullptr;
}

Material* Scene::untexturedMaterial() const
{
    return m_untexturedMaterial.get();
}

bool Scene::realizeAsset(const std::string& id, RenderSystem* renderSystem)
{
    if (!m_catalog || id.empty())
    {
        return false;
    }
    if (mesh(id) || material(id))
    {
        return true;
    }

    SaveCatalog::Asset* record = nullptr;
    for (auto& asset : m_catalog->assets)
    {
        if (asset.id == id)
        {
            record = &asset;
            break;
        }
    }
    if (!record || record->resident)
    {
        return false;
    }

    if (record->type == "mesh")
    {
        std::unique_ptr<Asset> loaded;
        // What a scene loaded on demand has of it in memory is the same file: it stays from
        // now on, and the objects that were brought keep drawing it.
        SceneOnDemand::MeshFile* brought = nullptr;
        if (m_onDemand)
        {
            const auto file = m_onDemand->meshes.find(id);
            brought = file != m_onDemand->meshes.end() ? &file->second : nullptr;
        }
        if (brought && brought->asset)
        {
            loaded = std::move(brought->asset);
        }
        else
        {
            auto path = std::filesystem::path(record->file);
            if (path.is_relative())
            {
                path = m_sourcePath.parent_path() / path;
            }
            loaded = Asset::load(path);
        }
        if (!loaded || !loaded->mesh())
        {
            return false;
        }
        m_catalog->meshIds.emplace(loaded->mesh(), id);
        invalidateInstantiateLookup();
        record->resident = true;
        record->source = nullptr;
        m_meshAssets.push_back(std::move(loaded));
        return true;
    }

    if (record->type != "material")
    {
        return false;
    }
    RenderSystem* system = renderSystem ? renderSystem : m_renderSystem;
    if (!system || !record->source.is_object())
    {
        return false;
    }

    PendingScene pending;
    AssetCatalog catalog;
    // With the scene's record of what waits: a material that does (waitAsset) is made
    // without its textures, which go there as a scene's load leaves them.
    bool made = false;
    {
        struct Lent
        {
            std::unique_ptr<SceneOnDemand>& home;
            std::unique_ptr<SceneOnDemand>& away;
            ~Lent() { home = std::move(away); }
        };
        pending.onDemand = std::move(m_onDemand);
        const Lent lent{m_onDemand, pending.onDemand};
        made = loadMaterialAsset(record->source, m_sourcePath.parent_path(), *system, catalog, pending) &&
               !pending.materials.empty() && !pending.assets.empty();
    }
    if (!made)
    {
        return false;
    }

    record->shader = pending.assets[0].shader;
    record->name = pending.assets[0].name;
    record->textures = std::move(pending.assets[0].textures);
    record->resident = true;
    record->source = nullptr;
    Material* live = pending.materials[0].get();
    m_catalog->materialIds.emplace(live, id);
    invalidateInstantiateLookup();
    m_materials.push_back(std::move(pending.materials[0]));
    for (auto& texture : pending.textures)
    {
        m_textures.push_back(std::move(texture));
    }
    return true;
}

namespace
{

bool treeUsesTexture(const Node& node, const Texture* texture);

// The names of a material's texture slots, each once.
constexpr const char* kMaterialTextureSlots[] = {"albedo", "normal", "metallic", "roughness", "faceMask"};

// Whether anything under the node draws the mesh, or stands on it.
bool meshInUse(Node& node, const Mesh* mesh)
{
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        const GameObject* drawn = object->asGameObject();
        const Collider* collider = object->asCollider();
        if ((drawn && drawn->mesh() == mesh) || (collider && collider->collisionMesh() == mesh))
        {
            return true;
        }
    }
    for (const auto& child : node.children())
    {
        if (child && meshInUse(*child, mesh))
        {
            return true;
        }
    }
    return false;
}

// Whether an object under the node that draws something has the texture on one of its
// materials. One that waits for its own does not count: it draws nothing of it.
bool drawnWithTexture(Node& node, const Texture* texture, const SceneOnDemand& all)
{
    for (const auto& object : node.objects())
    {
        const GameObject* drawn = object ? object->asGameObject() : nullptr;
        if (!drawn || !drawn->mesh())
        {
            continue;
        }
        const auto entry = all.objects.find(drawn);
        if (entry != all.objects.end() && !entry->second.here)
        {
            continue;
        }
        for (const Material* material : drawn->materials())
        {
            if (material && material->usesTexture(texture))
            {
                return true;
            }
        }
    }
    for (const auto& child : node.children())
    {
        if (child && drawnWithTexture(*child, texture, all))
        {
            return true;
        }
    }
    return false;
}

} // namespace

bool Scene::meshOnDemand(const GameObject* object) const
{
    return m_onDemand && object && m_onDemand->objects.count(object) != 0;
}

std::size_t Scene::bringMeshes(const std::vector<GameObject*>& objects, RenderSystem& renderSystem)
{
    if (!m_onDemand)
    {
        return 0;
    }
    SceneOnDemand& all = *m_onDemand;
    std::vector<std::pair<GameObject*, SceneOnDemand::Drawn*>> coming;
    // The files that are not in memory, each once.
    std::vector<SceneOnDemand::MeshFile*> meshes;
    std::vector<SceneOnDemand::Picture*> pictures;
    for (GameObject* object : objects)
    {
        const auto found = object ? all.objects.find(object) : all.objects.end();
        if (found == all.objects.end() || found->second.here)
        {
            continue;
        }
        SceneOnDemand::Drawn& drawn = found->second;
        drawn.here = true;
        coming.emplace_back(object, &drawn);
        if (!drawn.mesh.empty())
        {
            SceneOnDemand::MeshFile& file = all.meshes[drawn.mesh];
            // One that something else had read to stay (realizeAsset) is not read again.
            if (!file.asset && !mesh(drawn.mesh) && std::find(meshes.begin(), meshes.end(), &file) == meshes.end())
            {
                meshes.push_back(&file);
            }
            ++file.users;
        }
        // A picture counts the object once, however many of its materials name it.
        for (const Material* material : object->materials())
        {
            const auto slots = all.materials.find(material);
            if (slots == all.materials.end())
            {
                continue;
            }
            for (const SceneOnDemand::Slot& slot : slots->second)
            {
                SceneOnDemand::Picture& picture = all.pictures[slot.picture];
                if (std::find(drawn.held.begin(), drawn.held.end(), &picture) != drawn.held.end())
                {
                    continue;
                }
                drawn.held.push_back(&picture);
                ++picture.users;
                if (!picture.texture && std::find(pictures.begin(), pictures.end(), &picture) == pictures.end())
                {
                    pictures.push_back(&picture);
                }
            }
        }
    }
    if (coming.empty())
    {
        return 0;
    }

    std::vector<CompressedImage> copies(pictures.size());
    std::vector<Image> images(pictures.size());
    parallelJobs(meshes.size() + pictures.size(), [&](std::size_t job) {
        if (job < meshes.size())
        {
            meshes[job]->asset = Asset::load(meshes[job]->path);
            return;
        }
        const std::size_t at = job - meshes.size();
        const SceneOnDemand::Picture& picture = *pictures[at];
        if (!compressedTextureReady(renderSystem, picture.path, picture.space) ||
            !loadCompressedImage(compressedTexturePath(picture.path, picture.space), copies[at]))
        {
            loadImage(picture.path, images[at], picture.space);
        }
    });
    for (std::size_t at = 0; at < pictures.size(); ++at)
    {
        if (!copies[at].empty())
        {
            pictures[at]->texture = renderSystem.createCompressedTexture(copies[at]);
        }
        else if (!images[at].empty())
        {
            pictures[at]->texture = renderSystem.createTexture(images[at]);
        }
        if (!pictures[at]->texture)
        {
            logError("Scene: texture not read on demand: %s", pathToUtf8(pictures[at]->path).c_str());
        }
    }

    for (const auto& [object, drawn] : coming)
    {
        if (!drawn->mesh.empty())
        {
            const auto& asset = all.meshes[drawn->mesh].asset;
            Mesh* mesh = asset ? asset->mesh() : this->mesh(drawn->mesh);
            if (!mesh)
            {
                logError("Scene: mesh '%s' not read on demand", drawn->mesh.c_str());
            }
            object->setMesh(mesh);
            while (mesh && !object->materials().empty() && object->materials().size() < mesh->subMeshes().size())
            {
                object->addMaterial(object->materials().back());
            }
        }
        for (std::size_t index = 0; index < object->materials().size(); ++index)
        {
            const auto slots = all.materials.find(object->materials()[index]);
            if (slots == all.materials.end())
            {
                continue;
            }
            for (const SceneOnDemand::Slot& slot : slots->second)
            {
                Texture* texture = all.pictures[slot.picture].texture.get();
                object->materials()[index]->setSlotTexture(slot.slot.c_str(), texture);
                Texture* own = nullptr;
                if (object->usingMaterialInstance(index) && object->material(index)->slotTexture(slot.slot.c_str(), own) && !own)
                {
                    object->material(index)->setSlotTexture(slot.slot.c_str(), texture);
                }
            }
        }
    }
    return meshes.size() + pictures.size();
}

std::size_t Scene::releaseMeshes(const std::vector<GameObject*>& objects, RenderSystem& renderSystem)
{
    if (!m_onDemand)
    {
        return 0;
    }
    SceneOnDemand& all = *m_onDemand;
    bool any = all.loose;
    for (GameObject* object : objects)
    {
        const auto found = object ? all.objects.find(object) : all.objects.end();
        if (found == all.objects.end() || !found->second.here)
        {
            continue;
        }
        any = true;
        SceneOnDemand::Drawn& drawn = found->second;
        drawn.here = false;
        if (!drawn.mesh.empty())
        {
            object->setMesh(nullptr);
            --all.meshes[drawn.mesh].users;
        }
        for (SceneOnDemand::Picture* picture : drawn.held)
        {
            --picture->users;
            // Its own copies of the materials let go of the picture.
            for (std::size_t index = 0; picture->texture && index < object->materialInstanceCount(); ++index)
            {
                Material* own = const_cast<Material*>(object->materialInstance(index));
                for (const char* slot : kMaterialTextureSlots)
                {
                    Texture* has = nullptr;
                    if (own && own->slotTexture(slot, has) && has == picture->texture.get())
                    {
                        own->setSlotTexture(slot, nullptr);
                    }
                }
            }
        }
        drawn.held.clear();
    }
    if (!any || !m_root)
    {
        return 0;
    }
    all.loose = false;

    std::size_t gone = 0;
    bool waited = false;
    const auto idle = [&]() {
        if (!waited)
        {
            // An in-flight frame may still read it (Vulkan).
            renderSystem.waitIdle();
            waited = true;
        }
    };

    // A mesh that a behaviour gave to something else that draws it or stands on it stays
    // until a release that finds it on nothing: any later one looks again.
    std::vector<SceneOnDemand::MeshFile*> leaving;
    bool skinned = false;
    for (auto& entry : all.meshes)
    {
        SceneOnDemand::MeshFile& file = entry.second;
        if (file.users > 0 || !file.asset)
        {
            continue;
        }
        const Mesh* mesh = file.asset->mesh();
        if (mesh && meshInUse(*m_root, mesh))
        {
            all.loose = true;
            continue;
        }
        leaving.push_back(&file);
        skinned = skinned || (mesh && mesh->hasSkin());
    }
    if (skinned)
    {
        // Every Animator keeps what it worked out for a skin by the skin's address, the one
        // that poses a piece now and any that posed it before: all the scene's, those of a
        // subtree that was taken out of the tree (Node::removeChild) too, which may come back.
        for (const auto& entry : m_liveNodes)
        {
            for (const auto& object : entry.first->objects())
            {
                if (Animator* animator = object ? object->asAnimator() : nullptr)
                {
                    animator->forgetSkins();
                }
            }
        }
    }
    for (SceneOnDemand::MeshFile* file : leaving)
    {
        if (const Mesh* mesh = file->asset->mesh())
        {
            // Its buffers go with it: brought again, it is another mesh to the renderer.
            idle();
            renderSystem.forgetMesh(*mesh);
        }
        file->asset.reset();
        ++gone;
    }

    for (auto& entry : all.pictures)
    {
        SceneOnDemand::Picture& picture = entry.second;
        Texture* texture = picture.texture.get();
        if (picture.users > 0 || !texture)
        {
            continue;
        }
        if (drawnWithTexture(*m_root, texture, all))
        {
            all.loose = true;
            continue;
        }
        // The scene's materials let go of it where the scene put it. What has it after that
        // was given it by a behaviour (another material, an object's own copy of one, a
        // terrain's layer): it stays until a release that finds it on none.
        std::vector<std::pair<Material*, const SceneOnDemand::Slot*>> cleared;
        for (auto& [material, slots] : all.materials)
        {
            Material* target = const_cast<Material*>(material);
            for (const SceneOnDemand::Slot& slot : slots)
            {
                Texture* has = nullptr;
                if (slot.picture == entry.first && target->slotTexture(slot.slot.c_str(), has) && has == texture)
                {
                    target->setSlotTexture(slot.slot.c_str(), nullptr);
                    cleared.emplace_back(target, &slot);
                }
            }
        }
        const bool held = treeUsesTexture(*m_root, texture) ||
                          std::any_of(m_materials.begin(), m_materials.end(), [texture](const std::unique_ptr<Material>& one) {
                              return one && one->usesTexture(texture);
                          });
        if (held)
        {
            for (const auto& [material, slot] : cleared)
            {
                material->setSlotTexture(slot->slot.c_str(), texture);
            }
            all.loose = true;
            continue;
        }
        idle();
        renderSystem.forgetTexture(texture);
        picture.texture.reset();
        ++gone;
    }
    return gone;
}

void Scene::forgetOnDemand(const GameObject* object)
{
    if (m_onDemand && object)
    {
        forgetOnDemandObject(*m_onDemand, *object);
    }
}

bool Scene::waitAsset(const std::string& id)
{
    if (!m_onDemand || !m_catalog || id.empty())
    {
        return false;
    }
    SaveCatalog::Asset* record = nullptr;
    for (auto& asset : m_catalog->assets)
    {
        if (asset.id == id)
        {
            record = &asset;
            break;
        }
    }
    if (!record || record->resident)
    {
        return false;
    }
    if (record->type == "mesh")
    {
        m_onDemand->meshes[id].path = sceneFilePath(m_sourcePath.parent_path(), record->file);
        m_onDemand->waiting.insert(id);
        return true;
    }
    if (record->type != "material")
    {
        return false;
    }
    // Made as the scene's load makes one that waits: with its slots noted and no texture.
    m_onDemand->waiting.insert(id);
    if (!realizeAsset(id, m_renderSystem))
    {
        m_onDemand->waiting.erase(id);
        return false;
    }
    return true;
}

void Scene::keepOnDemandMaterial(const std::string& id)
{
    Material* found = m_onDemand ? material(id) : nullptr;
    if (!found)
    {
        return;
    }
    SceneOnDemand& all = *m_onDemand;
    const auto slots = all.materials.find(found);
    if (slots == all.materials.end() || all.kept.count(found) != 0)
    {
        return;
    }
    if (!m_renderSystem)
    {
        logError("Scene: the material '%s' waits for its textures, and there is no renderer to read them with", id.c_str());
        return;
    }
    all.kept.insert(found);
    for (const SceneOnDemand::Slot& slot : slots->second)
    {
        SceneOnDemand::Picture& picture = all.pictures[slot.picture];
        // Counted for the scene itself, and never taken back.
        ++picture.users;
        if (!picture.texture)
        {
            CompressedImage copy;
            Image image;
            if (!compressedTextureReady(*m_renderSystem, picture.path, picture.space) ||
                !loadCompressedImage(compressedTexturePath(picture.path, picture.space), copy))
            {
                loadImage(picture.path, image, picture.space);
            }
            if (!copy.empty())
            {
                picture.texture = m_renderSystem->createCompressedTexture(copy);
            }
            else if (!image.empty())
            {
                picture.texture = m_renderSystem->createTexture(image);
            }
            if (!picture.texture)
            {
                logError("Scene: texture not read on demand: %s", pathToUtf8(picture.path).c_str());
            }
        }
        found->setSlotTexture(slot.slot.c_str(), picture.texture.get());
    }
}

bool Scene::addMeshAsset(const std::string& id, const std::filesystem::path& file)
{
    if (!m_catalog || id.empty() || file.empty())
    {
        return false;
    }
    if (mesh(id))
    {
        return true;
    }
    if (hasAsset(id))
    {
        SaveCatalog::Asset* existing = nullptr;
        for (auto& asset : m_catalog->assets)
        {
            if (asset.id == id)
            {
                existing = &asset;
                break;
            }
        }
        if (existing && existing->type == "mesh" && !existing->resident)
        {
            return realizeAsset(id, m_renderSystem);
        }
        return true;
    }

    auto path = file;
    if (path.is_relative())
    {
        path = m_sourcePath.parent_path() / path;
    }

    auto loaded = Asset::load(path);
    if (!loaded || !loaded->mesh())
    {
        return false;
    }

    SaveCatalog::Asset record;
    record.id = id;
    record.type = "mesh";
    record.file = file.generic_string();
    m_catalog->meshIds.emplace(loaded->mesh(), id);
    m_catalog->assets.push_back(std::move(record));
    invalidateInstantiateLookup();
    m_meshAssets.push_back(std::move(loaded));
    // A VirtualGeometry drawn before its mesh was here found no virtualized form for the id.
    forgetVirtualMesh(id);
    return true;
}

bool Scene::addMaterialAsset(
    const std::string& id,
    const std::string& shader,
    const std::map<std::string, std::string>& textures,
    RenderSystem& renderSystem,
    float metallic,
    float roughness,
    const vector3& albedoColor,
    const vector3& emissiveColor,
    float emissiveIntensity)
{
    if (!m_catalog || id.empty())
    {
        return false;
    }
    if (material(id))
    {
        return true;
    }
    if (hasAsset(id))
    {
        SaveCatalog::Asset* existing = nullptr;
        for (auto& asset : m_catalog->assets)
        {
            if (asset.id == id)
            {
                existing = &asset;
                break;
            }
        }
        if (existing && existing->type == "material" && !existing->resident)
        {
            return realizeAsset(id, &renderSystem);
        }
        return true;
    }

    auto material = std::make_unique<Material>();
    material->setName(id);
    material->setShader(shader.empty() ? "gbuffer" : shader);
    material->setMetallic(metallic);
    material->setRoughness(roughness);
    material->setAlbedoColor(albedoColor);
    material->setEmissiveColor(emissiveColor);
    material->setEmissiveIntensity(emissiveIntensity);

    SaveCatalog::Asset record;
    record.id = id;
    record.type = "material";
    record.shader = material->shader();
    record.name = material->name();

    auto loadSlot = [&](const std::string& slot, const std::filesystem::path& file) -> bool {
        if (file.empty())
        {
            return true;
        }
        auto path = file;
        if (path.is_relative())
        {
            path = m_sourcePath.parent_path() / path;
        }
        const ColorSpace space = colorSpaceForSlot(slot, material->shader());
        auto texture = createCompressedMaterialTexture(renderSystem, path, space);
        if (!texture)
        {
            Image image;
            if (!loadImage(path, image, space))
            {
                logError(
                    "Material '%s' texture missing, skipped: %s",
                    id.c_str(),
                    pathToUtf8(path).c_str());
                return true;
            }
            texture = renderSystem.createTexture(image);
        }
        if (!texture)
        {
            logError(
                "Material '%s' could not create texture '%s'",
                id.c_str(),
                pathToUtf8(path).c_str());
            return true;
        }
        record.textures.emplace_back(slot, file.generic_string());
        if (!material->setSlotTexture(slot.c_str(), texture.get()))
        {
            return false;
        }
        m_textures.push_back(std::move(texture));
        return true;
    };

    for (const auto& entry : textures)
    {
        if (!loadSlot(entry.first, entry.second))
        {
            return false;
        }
    }

    m_catalog->materialIds.emplace(material.get(), id);
    m_catalog->assets.push_back(std::move(record));
    invalidateInstantiateLookup();
    m_materials.push_back(std::move(material));
    return true;
}

Scene::SaveCatalog::Asset* Scene::materialRecord(Material* material)
{
    if (!m_catalog || !material)
    {
        return nullptr;
    }
    auto it = m_catalog->materialIds.find(material);
    if (it == m_catalog->materialIds.end())
    {
        return nullptr;
    }
    for (auto& asset : m_catalog->assets)
    {
        if (asset.id == it->second && asset.type == "material")
        {
            return &asset;
        }
    }
    return nullptr;
}

const Scene::SaveCatalog::Asset* Scene::materialRecord(const Material* material) const
{
    return const_cast<Scene*>(this)->materialRecord(const_cast<Material*>(material));
}

void Scene::dropUnusedTexture(Texture* texture, RenderSystem& renderSystem)
{
    if (!texture)
    {
        return;
    }
    for (const auto& material : m_materials)
    {
        if (material && material->usesTexture(texture))
        {
            return;
        }
    }
    renderSystem.waitIdle();
    renderSystem.forgetTexture(texture);
    m_textures.erase(
        std::remove_if(
            m_textures.begin(),
            m_textures.end(),
            [texture](const std::unique_ptr<Texture>& owned) { return owned.get() == texture; }),
        m_textures.end());
}

bool Scene::createMaterialAsset(const std::string& id, const std::string& shader)
{
    if (!m_catalog || id.empty())
    {
        return false;
    }
    if (hasAsset(id))
    {
        return false;
    }

    auto material = std::make_unique<Material>();
    material->setName(id);
    material->setShader(shader.empty() ? "gbuffer" : shader);
    if (material->shader() == "gbuffer_toon" || material->shader() == "gbuffer_toon_cutout")
    {
        material->setMetallic(0.35f);
        material->setRoughness(0.2f);
    }
    else if (material->shader() == "gbuffer_comic" || material->shader() == "gbuffer_comic_nonormal" ||
             material->shader() == "gbuffer_comic_cutout" || material->shader() == "gbuffer_comic_nonormal_cutout")
    {
        material->setMetallic(0.4f);
        material->setRoughness(0.75f);
    }
    else if (material->shader() == "gbuffer_watercolor")
    {
        material->setMetallic(0.f);
        material->setRoughness(0.85f);
    }

    SaveCatalog::Asset record;
    record.id = id;
    record.type = "material";
    record.shader = material->shader();
    record.name = material->name();

    m_catalog->materialIds.emplace(material.get(), id);
    m_catalog->assets.push_back(std::move(record));
    invalidateInstantiateLookup();
    m_materials.push_back(std::move(material));
    return true;
}

bool Scene::setMaterialTexture(
    Material* material,
    const std::string& slot,
    const std::filesystem::path& file,
    RenderSystem& renderSystem)
{
    if (file.empty())
    {
        return clearMaterialTexture(material, slot, renderSystem);
    }
    SaveCatalog::Asset* record = materialRecord(material);
    if (!record)
    {
        return false;
    }

    auto path = file;
    if (path.is_relative())
    {
        path = m_sourcePath.parent_path() / path;
    }
    const ColorSpace space = colorSpaceForSlot(slot, material->shader());
    auto texture = createCompressedMaterialTexture(renderSystem, path, space);
    if (!texture)
    {
        Image image;
        if (!loadImage(path, image, space))
        {
            return false;
        }
        texture = renderSystem.createTexture(image);
    }
    if (!texture)
    {
        return false;
    }

    Texture* previous = nullptr;
    if (!material->setSlotTexture(slot.c_str(), texture.get(), &previous))
    {
        return false;
    }

    bool replaced = false;
    for (auto& entry : record->textures)
    {
        if (entry.first == slot)
        {
            entry.second = file.generic_string();
            replaced = true;
            break;
        }
    }
    if (!replaced)
    {
        record->textures.emplace_back(slot, file.generic_string());
    }
    m_textures.push_back(std::move(texture));
    dropUnusedTexture(previous, renderSystem);
    return true;
}

bool Scene::clearMaterialTexture(Material* material, const std::string& slot, RenderSystem& renderSystem)
{
    SaveCatalog::Asset* record = materialRecord(material);
    if (!record)
    {
        return false;
    }

    Texture* previous = nullptr;
    if (!material->setSlotTexture(slot.c_str(), nullptr, &previous))
    {
        return false;
    }

    record->textures.erase(
        std::remove_if(
            record->textures.begin(),
            record->textures.end(),
            [&slot](const std::pair<std::string, std::string>& entry) { return entry.first == slot; }),
        record->textures.end());
    dropUnusedTexture(previous, renderSystem);
    return true;
}

std::string Scene::materialTextureFile(const Material* material, const std::string& slot) const
{
    const SaveCatalog::Asset* record = materialRecord(material);
    if (!record)
    {
        return {};
    }
    for (const auto& entry : record->textures)
    {
        if (entry.first == slot)
        {
            return entry.second;
        }
    }
    return {};
}

namespace
{

void unassignAsset(Node& node, Mesh* mesh, Material* material, Material* fallback)
{
    for (const auto& object : node.objects())
    {
        GameObject* gameObject = object ? object->asGameObject() : nullptr;
        if (!gameObject)
        {
            continue;
        }
        if (mesh && gameObject->mesh() == mesh)
        {
            gameObject->setMesh(nullptr);
        }
        if (material)
        {
            bool uses = false;
            for (Material* slot : gameObject->materials())
            {
                if (slot == material)
                {
                    uses = true;
                    break;
                }
            }
            if (uses)
            {
                gameObject->setMaterial(fallback);
            }
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            unassignAsset(*child, mesh, material, fallback);
        }
    }
}

} // namespace

bool Scene::removeAsset(const std::string& id, RenderSystem& renderSystem)
{
    if (!m_catalog || id.empty() || !m_root)
    {
        return false;
    }

    SaveCatalog::Asset* record = nullptr;
    for (auto& asset : m_catalog->assets)
    {
        if (asset.id == id)
        {
            record = &asset;
            break;
        }
    }
    if (!record)
    {
        return false;
    }

    if (record->type == "mesh")
    {
        // Its virtualized form goes with it: the clusters read, the coarse form, the open file.
        forgetVirtualMesh(id);
        Mesh* target = mesh(id);
        if (target)
        {
            unassignAsset(*m_root, target, nullptr, nullptr);
            m_catalog->meshIds.erase(target);
            m_meshAssets.erase(
                std::remove_if(
                    m_meshAssets.begin(),
                    m_meshAssets.end(),
                    [target](const std::unique_ptr<Asset>& asset) {
                        return asset && asset->mesh() == target;
                    }),
                m_meshAssets.end());
        }
    }
    else if (record->type == "material")
    {
        Material* target = material(id);
        if (target)
        {
            Texture* albedo = target->albedo();
            Texture* normal = target->normal();
            unassignAsset(*m_root, nullptr, target, m_untexturedMaterial.get());
            target->setAlbedo(nullptr);
            target->setNormal(nullptr);
            dropUnusedTexture(albedo, renderSystem);
            dropUnusedTexture(normal, renderSystem);
            m_catalog->materialIds.erase(target);
            m_materials.erase(
                std::remove_if(
                    m_materials.begin(),
                    m_materials.end(),
                    [target](const std::unique_ptr<Material>& owned) { return owned.get() == target; }),
                m_materials.end());
        }
    }
    else
    {
        return false;
    }

    m_catalog->assets.erase(
        std::remove_if(
            m_catalog->assets.begin(),
            m_catalog->assets.end(),
            [&id](const SaveCatalog::Asset& asset) { return asset.id == id; }),
        m_catalog->assets.end());
    invalidateInstantiateLookup();
    return true;
}

bool Scene::renameAsset(const std::string& oldId, const std::string& newId)
{
    if (!m_catalog || oldId.empty() || newId.empty())
    {
        return false;
    }
    if (oldId == newId)
    {
        return true;
    }
    if (hasAsset(newId))
    {
        return false;
    }

    SaveCatalog::Asset* record = nullptr;
    for (auto& asset : m_catalog->assets)
    {
        if (asset.id == oldId)
        {
            record = &asset;
            break;
        }
    }
    if (!record)
    {
        return false;
    }

    // Mesh-only: Editor Library rename is mesh-only; bail before mutate.
    if (record->type != "mesh")
    {
        return false;
    }

    // What was read of its virtualized form is kept by the id: read again under the new one.
    forgetVirtualMesh(oldId);
    record->id = newId;
    invalidateInstantiateLookup();
    if (record->name == oldId || record->name.empty())
    {
        record->name = newId;
    }
    if (record->source.is_object())
    {
        record->source["id"] = newId;
        if (record->source.value("name", std::string()) == oldId)
        {
            record->source["name"] = newId;
        }
    }

    for (auto& entry : m_catalog->meshIds)
    {
        if (entry.second == oldId)
        {
            entry.second = newId;
        }
    }
    if (m_root)
    {
        std::vector<Node*> stack{m_root.get()};
        while (!stack.empty())
        {
            Node* node = stack.back();
            stack.pop_back();
            if (!node)
            {
                continue;
            }
            for (const auto& object : node->objects())
            {
                ParticleEmitter* emitter = object ? object->asParticleEmitter() : nullptr;
                if (emitter && emitter->meshId() == oldId)
                {
                    emitter->setMeshId(newId);
                }
                // A VirtualGeometry names its mesh by the id too.
                VirtualGeometry* drawn = object ? object->asVirtualGeometry() : nullptr;
                if (drawn && drawn->meshId() == oldId)
                {
                    drawn->setMeshId(newId);
                }
            }
            for (const auto& child : node->children())
            {
                if (child)
                {
                    stack.push_back(child.get());
                }
            }
        }
    }
    return true;
}

Node* Scene::createLightNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Light" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Light>());
    return node;
}

Node* Scene::createCameraNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Camera" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    auto camera = std::make_unique<Camera>();
    camera->setPriority(1);
    node->attach(std::move(camera));
    return node;
}

Node* Scene::createParticleNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Particles" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<ParticleEmitter>());
    return node;
}

Node* Scene::createLineNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Line" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<LineRenderer>());
    return node;
}

Node* Scene::createClothNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Cloth" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Cloth>());
    return node;
}

Node* Scene::createPuppetNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Puppet" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    // Under a character that has a rig it follows that one: a face on its head. Else it
    // gets its own, first: it is worked out before the puppet reads it, each frame.
    bool rigOver = false;
    for (const Node* at = parent; at && !rigOver; at = at->parent())
    {
        for (const auto& object : at->objects())
        {
            rigOver = rigOver || (object && object->asExpressionRig());
        }
    }
    if (!rigOver)
    {
        node->attach(std::make_unique<ExpressionRig>());
    }
    node->attach(std::make_unique<Puppet>());
    return node;
}

ExpressionRig* Scene::addExpressionRig(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (object && object->asExpressionRig())
        {
            return object->asExpressionRig();
        }
    }
    auto rig = std::make_unique<ExpressionRig>();
    ExpressionRig* made = rig.get();
    node->attach(std::move(rig));
    return made;
}

Node* Scene::createLiquidSurfaceNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Liquid Surface" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<LiquidSurface>());
    return node;
}

Node* Scene::createLiquidVolumeNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Liquid Volume" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<LiquidVolume>());
    return node;
}

Node* Scene::createLiquidEmitterNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Liquid Emitter" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<LiquidEmitter>());
    return node;
}

Node* Scene::createSwarmSpawnerNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Swarm Spawner" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<SwarmSpawner>());
    return node;
}

Node* Scene::createNavigationNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Navigation" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Navigation>());
    return node;
}

NavAgent* Scene::addNavAgent(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (NavAgent* existing = object ? object->asNavAgent() : nullptr)
        {
            return existing;
        }
    }
    auto agent = std::make_unique<NavAgent>();
    NavAgent* raw = agent.get();
    node->attach(std::move(agent));
    return raw;
}

Navigation* Scene::navigation()
{
    ensureFrameLists();
    for (NodeObject* object : m_lists.effects)
    {
        if (Navigation* found = object ? object->asNavigation() : nullptr)
        {
            return found;
        }
    }
    return nullptr;
}

bool Scene::requestNavigationBake()
{
    ensureFrameLists();
    bool any = false;
    for (NodeObject* object : m_lists.effects)
    {
        if (Navigation* found = object ? object->asNavigation() : nullptr)
        {
            found->requestBake();
            any = true;
        }
    }
    return any;
}

Navigation* Scene::navigationFor(float agentRadius)
{
    ensureFrameLists();
    Navigation* fits = nullptr;
    Navigation* widest = nullptr;
    for (NodeObject* object : m_lists.effects)
    {
        Navigation* found = object ? object->asNavigation() : nullptr;
        if (!found)
        {
            continue;
        }
        if (found->agentRadius() >= agentRadius - 1e-3f && (!fits || found->agentRadius() < fits->agentRadius()))
        {
            fits = found;
        }
        if (!widest || found->agentRadius() > widest->agentRadius())
        {
            widest = found;
        }
    }
    return fits ? fits : widest;
}

bool Scene::findPath(const vector3& from, const vector3& to, std::vector<vector3>& out)
{
    out.clear();
    const Navigation* found = navigation();
    return found && found->baked() && found->findPath(from, to, out);
}

Node* Scene::createDungeonBuilderNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Dungeon Builder" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<DungeonBuilder>());
    return node;
}

Node* Scene::createCityBuilderNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "City Builder" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<CityBuilder>());
    return node;
}

const nlohmann::json* Scene::prefabJson(const std::string& prefabId)
{
    ensurePrefabsLoaded();
    const PrefabRecord* record = findPrefab(prefabId);
    if (!record)
    {
        return nullptr;
    }
    const nlohmann::json& json = cachedPrefabJson(record->file);
    return json.is_object() && !prefabIsUi(json) ? &json : nullptr;
}

Node* Scene::createVirtualGeometryNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Virtual Geometry" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<VirtualGeometry>());
    return node;
}

VirtualGeometryStats Scene::virtualGeometryStats() const
{
    return m_virtualPass ? m_virtualPass->stats() : VirtualGeometryStats{};
}

void Scene::setVirtualGeometryMemory(std::size_t megabytes)
{
    m_virtualMemoryMb = std::clamp<std::size_t>(
        megabytes, VirtualGeometryPass::kLeastMemory / (1024u * 1024u), VirtualGeometryPass::kMostMemory / (1024u * 1024u));
    if (m_virtualPass)
    {
        m_virtualPass->setMemory(m_virtualMemoryMb * 1024u * 1024u);
    }
}

void Scene::setVirtualGeometryMeshOcclusion(bool on)
{
    m_virtualMeshOcclusion = on;
    if (m_virtualPass)
    {
        m_virtualPass->setMeshOcclusion(on);
    }
}

std::shared_ptr<const VirtualMeshData> Scene::virtualMeshData(const std::string& meshId)
{
    if (meshId.empty() || !m_catalog)
    {
        return nullptr;
    }
    if (!m_virtualMeshes)
    {
        m_virtualMeshes = std::make_unique<VirtualMeshes>();
    }
    const auto known = m_virtualMeshes->byId.find(meshId);
    if (known != m_virtualMeshes->byId.end())
    {
        return known->second;
    }
    std::shared_ptr<const VirtualMeshData> found;
    const std::filesystem::path file = virtualMeshFile(meshId);
    if (!file.empty() && files::exists(file))
    {
        // Its clusters' records and its coarse form; the pages stay in the file.
        auto data = std::make_shared<VirtualMeshData>();
        if (openVirtualMesh(file, *data))
        {
            found = std::move(data);
        }
    }
    m_virtualMeshes->byId.emplace(meshId, found);
    return found;
}

Mesh* Scene::virtualProxyMesh(const std::shared_ptr<const VirtualMeshData>& data)
{
    if (!data)
    {
        return nullptr;
    }
    if (!m_virtualMeshes)
    {
        m_virtualMeshes = std::make_unique<VirtualMeshes>();
    }
    const auto known = m_virtualMeshes->proxies.find(data.get());
    if (known != m_virtualMeshes->proxies.end())
    {
        if (known->second.data.lock() == data)
        {
            return known->second.mesh.get();
        }
        // Another data's, that went and left its address to this one.
        if (known->second.mesh)
        {
            m_virtualMeshes->retired.push_back({std::move(known->second.mesh), std::chrono::steady_clock::now()});
        }
        m_virtualMeshes->proxies.erase(known);
    }
    sweepVirtualProxies();
    VirtualMeshes::Proxy proxy;
    proxy.data = data;
    auto mesh = std::make_unique<Mesh>();
    if (buildVirtualProxyMesh(*data, *mesh))
    {
        proxy.mesh = std::move(mesh);
    }
    Mesh* made = proxy.mesh.get();
    m_virtualMeshes->proxies.emplace(data.get(), std::move(proxy));
    return made;
}

Mesh* Scene::virtualProxyMesh(const std::string& meshId)
{
    return virtualProxyMesh(virtualMeshData(meshId));
}

Mesh* Scene::virtualProxyMesh(VirtualGeometry& object)
{
    ensureVirtualData(object, object.node() ? object.node()->name().c_str() : "");
    return virtualProxyMesh(object.data());
}

Mesh* Scene::colliderMesh(const std::string& meshId, bool coarse)
{
    if (meshId.empty())
    {
        return nullptr;
    }
    if (coarse)
    {
        if (Mesh* proxy = virtualProxyMesh(meshId))
        {
            return proxy;
        }
        if (m_virtualMeshes && m_virtualMeshes->noCoarse.insert(meshId).second)
        {
            logWarn("Collider mesh '%s' has no virtualized form; the collider is made of the authored mesh", meshId.c_str());
        }
    }
    return mesh(meshId);
}

void Scene::forgetVirtualMesh(const std::string& meshId)
{
    if (meshId.empty())
    {
        return;
    }
    std::shared_ptr<const VirtualMeshData> data;
    if (m_virtualMeshes)
    {
        const auto known = m_virtualMeshes->byId.find(meshId);
        if (known != m_virtualMeshes->byId.end())
        {
            data = std::move(known->second);
            m_virtualMeshes->byId.erase(known);
        }
        m_virtualMeshes->noCoarse.erase(meshId);
        m_virtualMeshes->noClusters.erase(meshId);
        const auto proxy = data ? m_virtualMeshes->proxies.find(data.get()) : m_virtualMeshes->proxies.end();
        if (proxy != m_virtualMeshes->proxies.end())
        {
            if (proxy->second.mesh)
            {
                m_virtualMeshes->retired.push_back({std::move(proxy->second.mesh), std::chrono::steady_clock::now()});
            }
            m_virtualMeshes->proxies.erase(proxy);
        }
        sweepVirtualProxies();
    }
    // The nodes that draw it: the ones the scene gave this data to, and the ones that found
    // none. One that code gave its own clusters keeps them.
    if (m_root)
    {
        std::vector<Node*> stack{m_root.get()};
        while (!stack.empty())
        {
            Node* node = stack.back();
            stack.pop_back();
            for (const auto& object : node->objects())
            {
                VirtualGeometry* drawn = object ? object->asVirtualGeometry() : nullptr;
                if (!drawn || drawn->meshId() != meshId)
                {
                    continue;
                }
                if (data && drawn->data() == data)
                {
                    drawn->setData(nullptr);
                }
                drawn->setDataMissing(false);
            }
            for (const auto& child : node->children())
            {
                if (child)
                {
                    stack.push_back(child.get());
                }
            }
        }
    }
    // The pass holds the data of every mesh it drew, and its pages.
    if (data && m_virtualPass)
    {
        m_virtualPass->forgetMeshes();
    }
}

void Scene::sweepVirtualProxies()
{
    if (!m_virtualMeshes)
    {
        return;
    }
    VirtualMeshes& meshes = *m_virtualMeshes;
    // The coarse forms of data that went: nothing can ask for them again.
    for (auto it = meshes.proxies.begin(); it != meshes.proxies.end();)
    {
        if (!it->second.data.expired())
        {
            ++it;
            continue;
        }
        if (it->second.mesh)
        {
            meshes.retired.push_back({std::move(it->second.mesh), std::chrono::steady_clock::now()});
        }
        it = meshes.proxies.erase(it);
    }
    // One let go a moment ago may be in the frame being drawn: it waits a second.
    const auto now = std::chrono::steady_clock::now();
    bool due = false;
    for (const VirtualMeshes::Retired& entry : meshes.retired)
    {
        due = due || now - entry.at >= std::chrono::seconds(1);
    }
    if (!due)
    {
        return;
    }
    // And the ones a collider is still made of stay for as long as it is.
    std::unordered_set<const Mesh*> held;
    if (m_root)
    {
        std::vector<Node*> stack{m_root.get()};
        while (!stack.empty())
        {
            Node* node = stack.back();
            stack.pop_back();
            for (const auto& object : node->objects())
            {
                const Collider* collider = object ? object->asCollider() : nullptr;
                if (collider && collider->collisionMesh())
                {
                    held.insert(collider->collisionMesh());
                }
            }
            for (const auto& child : node->children())
            {
                if (child)
                {
                    stack.push_back(child.get());
                }
            }
        }
    }
    meshes.retired.erase(
        std::remove_if(
            meshes.retired.begin(),
            meshes.retired.end(),
            [&](const VirtualMeshes::Retired& entry) {
                return now - entry.at >= std::chrono::seconds(1) && held.count(entry.mesh.get()) == 0;
            }),
        meshes.retired.end());
}

std::filesystem::path Scene::virtualMeshFile(const std::string& meshId) const
{
    if (meshId.empty() || !m_catalog)
    {
        return {};
    }
    for (const SaveCatalog::Asset& asset : m_catalog->assets)
    {
        if (asset.id != meshId || asset.type != "mesh" || asset.file.empty())
        {
            continue;
        }
        return virtualMeshFileOf(pathFromUtf8(asset.file));
    }
    return {};
}

std::filesystem::path Scene::virtualMeshFileOf(const std::filesystem::path& meshFile) const
{
    if (meshFile.empty())
    {
        return {};
    }
    // Beside the mesh's own file, with another extension.
    std::filesystem::path file = meshFile;
    if (file.is_relative())
    {
        file = m_sourcePath.parent_path() / file;
    }
    file.replace_extension(".mhvmesh");
    return file;
}

void Scene::ensureVirtualData(VirtualGeometry& object, const char* nodeName)
{
    if (object.data() || object.dataMissing() || object.meshId().empty())
    {
        return;
    }
    if (std::shared_ptr<const VirtualMeshData> data = virtualMeshData(object.meshId()))
    {
        object.setData(std::move(data));
        return;
    }
    object.setDataMissing(true);
    // Said once a mesh: a scene may draw it under hundreds of nodes.
    if (m_virtualMeshes && m_virtualMeshes->noClusters.insert(object.meshId()).second)
    {
        logWarn(
            "Virtual geometry '%s': mesh '%s' has no virtualized form; it is drawn whole, and so is every other node of it", nodeName,
            object.meshId().c_str());
    }
}

Node* Scene::createDestructibleNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Destructible" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Destructible>());
    return node;
}

Rubble& Scene::rubble()
{
    if (!m_rubbleSystem)
    {
        m_rubbleSystem = std::make_unique<Rubble>();
        m_rubbleSystem->setHeapLayer(m_rubbleLayer);
        m_rubbleSystem->setHeapSolid(m_rubbleSolid);
    }
    return *m_rubbleSystem;
}

void Scene::setRubbleSolid(bool solid)
{
    m_rubbleSolid = solid;
    if (m_rubbleSystem)
    {
        m_rubbleSystem->setHeapSolid(solid);
    }
}

bool Scene::rubbleSolid() const
{
    // The rubble itself says, once it is made: game code may have set it there.
    return m_rubbleSystem ? m_rubbleSystem->heapSolid() : m_rubbleSolid;
}

void Scene::setRubbleFloors(bool floors)
{
    m_rubbleFloors = floors;
}

void Scene::setRubbleLayer(std::uint32_t layer)
{
    if (layer == 0 || (layer & (layer - 1)) != 0)
    {
        return;
    }
    m_rubbleLayer = layer;
    if (m_rubbleSystem)
    {
        m_rubbleSystem->setHeapLayer(layer);
    }
}

std::uint32_t Scene::rubbleLayer() const
{
    return m_rubbleSystem ? m_rubbleSystem->heapLayer() : m_rubbleLayer;
}

Destructible* Scene::addDestructible(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (object && object->asDestructible())
        {
            return object->asDestructible();
        }
    }
    auto destructible = std::make_unique<Destructible>();
    Destructible* made = destructible.get();
    node->attach(std::move(destructible));
    return made;
}

int Scene::damage(const vector3& point, float radius, float amount, Node* by)
{
    ensureFrameLists();
    // The list is copied: what breaks may tell a handler that changes the scene.
    std::vector<Destructible*> all;
    for (NodeObject* object : m_lists.effects)
    {
        if (Destructible* destructible = object ? object->asDestructible() : nullptr)
        {
            all.push_back(destructible);
        }
    }
    int broken = 0;
    for (Destructible* destructible : all)
    {
        broken += destructible->damage(point, radius, amount, by);
    }
    return broken;
}

Node* Scene::createMeshInstancesNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Mesh Instances" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<MeshInstances>());
    return node;
}

Node* Scene::createSwarmNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Swarm" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    auto swarm = std::make_unique<Swarm>();
    const Matrix4& world = node->worldMatrix();
    swarm->setGoal({world.m[12], world.m[13], world.m[14]});
    node->attach(std::move(swarm));
    return node;
}

Node* Scene::createSpringBonesNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Spring Bones" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<SpringBones>());
    return node;
}

Node* Scene::createTailAnimatorNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Tail Animator" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<TailAnimator>());
    return node;
}

Node* Scene::createWindNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Wind" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Wind>());
    return node;
}

Node* Scene::createRopeNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Rope" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Rope>());
    return node;
}

bool Scene::ropeEndWorld(const Rope& rope, const Matrix4& world, vector3& out) const
{
    if (rope.end() == Rope::End::Point)
    {
        // In metres, whatever the scale of the nodes above.
        const Matrix4 frame = softBodyFrame(world);
        const Matrix4& world = frame;
        const vector3& p = rope.endPoint();
        out = {
            world.m[0] * p.x + world.m[4] * p.y + world.m[8] * p.z + world.m[12],
            world.m[1] * p.x + world.m[5] * p.y + world.m[9] * p.z + world.m[13],
            world.m[2] * p.x + world.m[6] * p.y + world.m[10] * p.z + world.m[14]};
        return true;
    }
    if (rope.end() != Rope::End::Node || !m_root || rope.endNode().empty())
    {
        return false;
    }
    // Names joined by '/', from the root. The root's own name may lead.
    const std::string& path = rope.endNode();
    const Node* current = m_root.get();
    std::size_t begin = 0;
    bool first = true;
    while (begin <= path.size())
    {
        std::size_t slash = path.find('/', begin);
        if (slash == std::string::npos)
        {
            slash = path.size();
        }
        const std::string name = path.substr(begin, slash - begin);
        begin = slash + 1;
        if (name.empty())
        {
            continue;
        }
        if (first && name == current->name())
        {
            first = false;
            continue;
        }
        first = false;
        const Node* found = nullptr;
        for (const auto& child : current->children())
        {
            if (child && child->name() == name)
            {
                found = child.get();
                break;
            }
        }
        if (!found)
        {
            current = nullptr;
            break;
        }
        current = found;
    }
    if (!current && path.find('/') == std::string::npos)
    {
        // A bare name: the first node called that, anywhere in the scene.
        current = m_root->find(path);
    }
    if (!current)
    {
        return false;
    }
    const Matrix4& target = current->worldMatrix();
    out = {target.m[12], target.m[13], target.m[14]};
    return true;
}

Node* Scene::createReactiveFogNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Reactive Fog" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<ReactiveFog>());
    return node;
}


Node* Scene::createSoundNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Sound" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    addSound(node);
    return node;
}

Node* Scene::createAnimatorNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Animator" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    addAnimator(node);
    return node;
}

Animator* Scene::addAnimator(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (Animator* existing = object ? object->asAnimator() : nullptr)
        {
            return existing;
        }
    }
    auto animator = std::make_unique<Animator>();
    Animator* raw = animator.get();
    node->attach(std::move(animator));
    return raw;
}

VideoPlayer* Scene::addVideoPlayer(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (VideoPlayer* existing = object ? object->asVideoPlayer() : nullptr)
        {
            return existing;
        }
    }
    auto player = std::make_unique<VideoPlayer>();
    VideoPlayer* raw = player.get();
    raw->setHeld(m_videosHeld);
    node->attach(std::move(player));
    return raw;
}

CameraScreen* Scene::addCameraScreen(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (CameraScreen* existing = object ? object->asCameraScreen() : nullptr)
        {
            return existing;
        }
    }
    auto screen = std::make_unique<CameraScreen>();
    CameraScreen* raw = screen.get();
    node->attach(std::move(screen));
    return raw;
}

void Scene::cameraScreensDue(std::vector<CameraScreen*>& out)
{
    out.clear();
    // Only while the scene runs: in the editor a screen shows its own material.
    if (!m_physicsStepping || !m_root)
    {
        return;
    }
    ensureFrameLists();
    // The view the scene was last drawn with, which at this point of a frame is the one the
    // game is seen through: a screen out of it needs no picture.
    const bool viewed = m_givenView || m_poseViewValid;
    const Frustum view = viewed ? extractFrustum(m_givenView ? m_givenViewProj : m_poseViewProj) : Frustum{};
    std::vector<CameraScreen*> due;
    for (NodeObject* object : m_lists.effects)
    {
        CameraScreen* screen = object ? object->asCameraScreen() : nullptr;
        Node* node = screen ? screen->node() : nullptr;
        if (!node || screen->camera().empty())
        {
            continue;
        }
        // Counted for every screen, in view or out: one that comes back into view after its
        // wait is given a picture at once, not the old one for as long again.
        const bool turn = screen->due();
        if (screen->whenVisible() && viewed)
        {
            const Mesh* mesh = nullptr;
            for (const auto& other : node->objects())
            {
                const GameObject* drawn = other ? other->asGameObject() : nullptr;
                mesh = drawn && drawn->mesh() ? drawn->mesh() : mesh;
            }
            if (mesh && !mesh->bounds().empty)
            {
                const Aabb& local = mesh->bounds();
                const Matrix4& world = node->worldMatrix();
                Aabb box;
                for (int corner = 0; corner < 8; ++corner)
                {
                    const vector3 at{(corner & 1) ? local.max.x : local.min.x, (corner & 2) ? local.max.y : local.min.y,
                                     (corner & 4) ? local.max.z : local.min.z};
                    const vector3 placed{
                        world.m[0] * at.x + world.m[4] * at.y + world.m[8] * at.z + world.m[12],
                        world.m[1] * at.x + world.m[5] * at.y + world.m[9] * at.z + world.m[13],
                        world.m[2] * at.x + world.m[6] * at.y + world.m[10] * at.z + world.m[14]};
                    if (corner == 0)
                    {
                        box.min = placed;
                        box.max = placed;
                    }
                    else
                    {
                        box.min = {std::min(box.min.x, placed.x), std::min(box.min.y, placed.y), std::min(box.min.z, placed.z)};
                        box.max = {std::max(box.max.x, placed.x), std::max(box.max.y, placed.y), std::max(box.max.z, placed.z)};
                    }
                }
                box.empty = false;
                if (!frustumContains(view, box))
                {
                    continue;
                }
            }
        }
        if (turn)
        {
            due.push_back(screen);
        }
    }
    // A frame draws no more than this many, each being a frame's work: the rest stay due,
    // and the turn goes round so that none waits for ever.
    constexpr std::size_t kMost = 4;
    if (due.size() <= kMost)
    {
        out = std::move(due);
        return;
    }
    for (std::size_t i = 0; i < kMost; ++i)
    {
        out.push_back(due[(m_screenTurn + i) % due.size()]);
    }
    m_screenTurn += kMost;
}

bool Scene::beginScreenDraw(CameraScreen& screen)
{
    m_screenCamera = nullptr;
    m_screenAspect = 0.f;
    if (!m_root || screen.camera().empty())
    {
        return false;
    }
    m_screenCamera = cameraNamed(screen.camera());
    if (!m_screenCamera)
    {
        return false;
    }
    m_screenAspect = static_cast<float>(screen.width()) / static_cast<float>(screen.height());
    return true;
}

Camera* Scene::cameraNamed(const std::string& name) const
{
    if (!m_root || name.empty())
    {
        return nullptr;
    }
    ensureFrameLists();
    // The cameras, not the nodes: another node may have the name and no camera.
    for (Camera* camera : m_lists.cameras)
    {
        const Node* holder = camera ? camera->node() : nullptr;
        if (holder && holder->name() == name && holder->activeInHierarchy())
        {
            return camera;
        }
    }
    return nullptr;
}

LightSelectionState& Scene::lightSelection()
{
    // A frame from another camera than the one the game is seen through, a screen's or a
    // capture's, keeps its own: with one for all, each frame would undo the other's choice
    // and the lights past the cap would change every frame.
    const Camera* side = m_screenCamera ? m_screenCamera : (m_captureStage == CaptureStage::Drawing ? m_captureCamera : nullptr);
    if (!side)
    {
        return m_lightSelection;
    }
    for (auto& kept : m_sideLightSelection)
    {
        if (kept.first == side)
        {
            return kept.second;
        }
    }
    if (m_sideLightSelection.size() >= 16)
    {
        // Cameras that came and went: start over.
        m_sideLightSelection.clear();
    }
    m_sideLightSelection.emplace_back(side, LightSelectionState{});
    return m_sideLightSelection.back().second;
}

void Scene::endScreenDraw()
{
    m_screenCamera = nullptr;
    m_screenAspect = 0.f;
}

bool Scene::hasCameraScreen(const CameraScreen* screen) const
{
    if (!screen)
    {
        return false;
    }
    ensureFrameLists();
    for (const NodeObject* object : m_lists.effects)
    {
        if (object == screen)
        {
            return true;
        }
    }
    return false;
}

void Scene::setVideosHeld(bool held)
{
    m_videosHeld = held;
    if (!m_root)
    {
        return;
    }
    std::vector<Node*> stack{m_root.get()};
    while (!stack.empty())
    {
        Node* node = stack.back();
        stack.pop_back();
        for (const auto& object : node->objects())
        {
            if (VideoPlayer* player = object ? object->asVideoPlayer() : nullptr)
            {
                player->setHeld(held);
            }
        }
        for (const auto& child : node->children())
        {
            if (child)
            {
                stack.push_back(child.get());
            }
        }
    }
}

Sound* Scene::addSound(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (Sound* existing = object ? object->asSound() : nullptr)
        {
            return existing;
        }
    }
    auto sound = std::make_unique<Sound>();
    Sound* raw = sound.get();
    node->attach(std::move(sound));
    return raw;
}


Node* Scene::createSpriteNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Sprite" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Sprite>());
    return node;
}

Node* Scene::createTilemapNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Tilemap" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    node->attach(std::make_unique<Tilemap>());
    return node;
}


Material* Scene::ensureTerrainLayeredMaterial()
{
    if (Material* existing = material("terrain_layered"))
    {
        return existing;
    }
    if (!m_catalog || !m_renderSystem)
    {
        return nullptr;
    }

    const char* files[4] = {
        Terrain::defaultLayerAlbedoFile(0),
        Terrain::defaultLayerAlbedoFile(1),
        Terrain::defaultLayerAlbedoFile(2),
        Terrain::defaultLayerAlbedoFile(3),
    };

    std::map<std::string, std::string> textures;
    textures.emplace("albedo", files[0]);
    textures.emplace("normal", files[1]);
    textures.emplace("metallic", files[2]);
    textures.emplace("roughness", files[3]);

    if (!addMaterialAsset("terrain_layered", "gbuffer_terrain", textures, *m_renderSystem))
    {
        // addMaterialAsset returns true if already present; false on load failure.
        if (Material* existing = material("terrain_layered"))
        {
            return existing;
        }
        // Fallback: create shader-only material and bind via ensureFileTexture (sRGB).
        if (!createMaterialAsset("terrain_layered", "gbuffer_terrain"))
        {
            return material("terrain_layered");
        }
        Material* mat = material("terrain_layered");
        if (!mat)
        {
            return nullptr;
        }
        Texture* layers[4] = {
            ensureFileTexture(files[0], *m_renderSystem),
            ensureFileTexture(files[1], *m_renderSystem),
            ensureFileTexture(files[2], *m_renderSystem),
            ensureFileTexture(files[3], *m_renderSystem),
        };
        mat->setAlbedo(layers[0]);
        mat->setNormal(layers[1]);
        mat->setMetallicMap(layers[2]);
        mat->setRoughnessMap(layers[3]);
        mat->setTerrainBlend(
            Terrain::kDefaultMaxHeight,
            Terrain::kDefaultWorldTiling,
            Terrain::kDefaultHeightDirtStart,
            Terrain::kDefaultHeightRockStart,
            Terrain::kDefaultHeightSnowStart,
            Terrain::kDefaultSlopeStart,
            Terrain::kDefaultSlopeFull,
            Terrain::kDefaultTriplanarStrength);
        if (SaveCatalog::Asset* record = materialRecord(mat))
        {
            record->shader = "gbuffer_terrain";
            record->textures.clear();
            const char* slots[] = {"albedo", "normal", "metallic", "roughness"};
            for (int i = 0; i < 4; ++i)
            {
                if (layers[i])
                {
                    record->textures.emplace_back(slots[i], files[i]);
                }
            }
        }
        return mat;
    }

    Material* mat = material("terrain_layered");
    if (mat)
    {
        mat->setTerrainBlend(
            Terrain::kDefaultMaxHeight,
            Terrain::kDefaultWorldTiling,
            Terrain::kDefaultHeightDirtStart,
            Terrain::kDefaultHeightRockStart,
            Terrain::kDefaultHeightSnowStart,
            Terrain::kDefaultSlopeStart,
            Terrain::kDefaultSlopeFull,
            Terrain::kDefaultTriplanarStrength);
    }
    return mat;
}

void Scene::resolveTerrainLayerTextures(Terrain& terrain)
{
    if (!m_renderSystem)
    {
        return;
    }
    terrain.ensureDefaultLayerIds();
    for (int i = 0; i < Terrain::kLayerCount; ++i)
    {
        const std::string& file = terrain.layerAlbedoId(i);
        if (file.empty())
        {
            terrain.setLayerAlbedo(i, nullptr);
            continue;
        }
        terrain.setLayerAlbedo(i, ensureFileTexture(file, *m_renderSystem));
    }
}

Node* Scene::createTerrainNode(Node* parent, std::string name)
{
    Node* host = parent ? parent : m_root.get();
    Material* material = ensureTerrainLayeredMaterial();
    if (!material)
    {
        material = untexturedMaterial();
    }
    Node* node = GenerateTerrain(
        *this,
        host,
        Terrain::kDefaultMapSize,
        Terrain::kDefaultMaxHeight,
        Terrain::kDefaultNoiseScale,
        Terrain::kDefaultResolution,
        material,
        Terrain::kDefaultSeed);
    if (node && !name.empty())
    {
        node->setName(std::move(name));
    }
    return node;
}

Node* Scene::createRagdollNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Ragdoll" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    auto ragdoll = std::make_unique<Ragdoll>();
    Ragdoll* raw = ragdoll.get();
    node->attach(std::move(ragdoll));
    raw->fillHumanoid();
    return node;
}

SoftBody* Scene::addSoftBody(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (object && object->asSoftBody())
        {
            return object->asSoftBody();
        }
    }
    auto soft = std::make_unique<SoftBody>();
    SoftBody* raw = soft.get();
    node->attach(std::move(soft));
    return raw;
}

Vehicle* Scene::addVehicle(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (object && object->asVehicle())
        {
            return object->asVehicle();
        }
    }
    auto vehicle = std::make_unique<Vehicle>();
    Vehicle* raw = vehicle.get();
    // Four wheels at the corners of the node's box collider, or of a car-sized box.
    vector3 center{0.f, 0.f, 0.f};
    vector3 halfExtents{0.9f, 0.4f, 2.f};
    for (const auto& object : node->objects())
    {
        const Collider* collider = object ? object->asCollider() : nullptr;
        if (collider && collider->shape() == ColliderShape::Box)
        {
            center = collider->center();
            halfExtents = collider->halfExtents();
            break;
        }
    }
    raw->fillCar(center, halfExtents);
    node->attach(std::move(vehicle));
    return raw;
}

Joint* Scene::addJoint(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    auto joint = std::make_unique<Joint>();
    Joint* raw = joint.get();
    node->attach(std::move(joint));
    return raw;
}

Collider* Scene::addCollider(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (object && object->asCollider())
        {
            logError("Node '%s' already has a collider; collider refused", node->name().c_str());
            return nullptr;
        }
        if (object && object->asCharacterController())
        {
            logError("Node '%s' already has a character; collider refused", node->name().c_str());
            return nullptr;
        }
    }
    auto collider = std::make_unique<Collider>();
    Collider* raw = collider.get();
    node->attach(std::move(collider));
    PhysicsWorld* world = boundPhysics();
    if (world && node->activeInHierarchy())
    {
        world->bind(*raw);
    }
    return raw;
}

CharacterController* Scene::addCharacter(Node* node)
{
    if (!node)
    {
        return nullptr;
    }
    for (const auto& object : node->objects())
    {
        if (CharacterController* existing = object ? object->asCharacterController() : nullptr)
        {
            return existing;
        }
        if (object && object->asCollider())
        {
            logError("Node '%s' already has a collider; character refused", node->name().c_str());
            return nullptr;
        }
    }
    auto character = std::make_unique<CharacterController>();
    CharacterController* raw = character.get();
    node->attach(std::move(character));
    PhysicsWorld* world = boundPhysics();
    if (world && node->activeInHierarchy())
    {
        world->bind(*raw);
    }
    return raw;
}

Node* Scene::createCharacterNode(Node* parent, std::string name)
{
    Node* node = createEmptyNode(parent, name.empty() ? "Character" : std::move(name));
    if (!node)
    {
        return nullptr;
    }
    addCharacter(node);
    return node;
}

namespace
{

bool isEffect(NodeObject& object)
{
    return object.asParticleEmitter() || object.asSprite() || object.asSound() || object.asTilemap() ||
           object.asLineRenderer() || object.asReactiveFog() || object.asCloth() || object.asRope() || object.asSoftBody() || object.asSpringBones() || object.asTailAnimator() || object.asWind() || object.asRagdoll() ||
           object.asSwarm() || object.asSwarmSpawner() || object.asLiquidVolume() || object.asLiquidEmitter() ||
           object.asLiquidSurface() || object.asExpressionRig() || object.asPuppet() || object.asVideoPlayer() || object.asCameraScreen() ||
           object.asMeshInstances() || object.asVirtualGeometry() || object.asNavigation() || object.asNavAgent() || object.asDungeonBuilder() ||
           object.asCityBuilder() || object.asDestructible();
}

// One depth-first walk fills every list. A camera is kept under an inactive node too
// (camera() filters by enabled); everything else stops at an inactive node.
template <typename Lists>
void collectFrameLists(const Node& node, bool active, Lists& out)
{
    active = active && node.active();
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (Camera* camera = object->asCamera())
        {
            out.cameras.push_back(camera);
        }
        if (!active)
        {
            continue;
        }
        if (GameObject* gameObject = object->asGameObject())
        {
            out.renderables.push_back(gameObject);
        }
        else if (Light* light = object->asLight())
        {
            out.lights.push_back(light);
        }
        else if (Animator* animator = object->asAnimator())
        {
            out.animators.push_back(animator);
        }
        else if (isEffect(*object))
        {
            out.effects.push_back(object.get());
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            collectFrameLists(*child, active, out);
        }
    }
}

LightData worldLight(const Light& light, const Matrix4& world)
{
    LightData data = light.data();
    data.position = {world.m[12], world.m[13], world.m[14]};
    data.direction = vector3{-world.m[8], -world.m[9], -world.m[10]}.normalized();
    // The same light gives the same value every frame, which is all the shadow atlas asks.
    data.id = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(&light));
    return data;
}

// Runs fn over a snapshot of a list. fn may change the scene (an emitter spawning or
// discarding mesh particles, an animation event a behaviour answers).
// - After a removal, the rest of the pass is checked against the rebuilt list, so nothing
//   freed is touched.
// - Objects the pass added (a sub-emitter prefab spawned by a dying particle) run in the
//   same frame, in further passes over only the new objects.
template <typename T, typename Rebuild, typename Fn>
void visitSnapshot(
    std::vector<T*>& snapshot,
    const std::vector<T*>& list,
    const std::uint64_t& structureVersion,
    const std::uint64_t& removalVersion,
    Rebuild&& rebuild,
    Fn&& fn)
{
    // Bounds a prefab that spawns itself on every update.
    constexpr int kMaxPasses = 16;
    snapshot.assign(list.begin(), list.end());
    std::unordered_set<const T*> done;
    for (int pass = 0; pass < kMaxPasses && !snapshot.empty(); ++pass)
    {
        const std::uint64_t structureAtStart = structureVersion;
        std::uint64_t seenRemoval = removalVersion;
        std::unordered_set<const T*> live;
        bool checking = false;
        for (T* item : snapshot)
        {
            if (checking && live.find(item) == live.end())
            {
                continue;
            }
            fn(*item);
            if (removalVersion != seenRemoval)
            {
                seenRemoval = removalVersion;
                const std::vector<T*>& now = rebuild();
                live.clear();
                live.insert(now.begin(), now.end());
                checking = true;
            }
        }
        if (structureVersion == structureAtStart)
        {
            break;
        }
        done.insert(snapshot.begin(), snapshot.end());
        const std::vector<T*>& now = rebuild();
        snapshot.clear();
        for (T* item : now)
        {
            if (done.find(item) == done.end())
            {
                snapshot.push_back(item);
            }
        }
    }
    snapshot.clear();
}

} // namespace

void Scene::ensureFrameLists() const
{
    if (m_lists.version == m_structureVersion && m_lists.root == m_root.get())
    {
        return;
    }
    m_lists.renderables.clear();
    m_lists.lights.clear();
    m_lists.cameras.clear();
    m_lists.animators.clear();
    m_lists.effects.clear();
    if (m_root)
    {
        collectFrameLists(*m_root, true, m_lists);
    }
    m_lists.version = m_structureVersion;
    m_lists.root = m_root.get();
}

bool Scene::posedThisUpdate(const Animator& animator) const
{
    const LodSettings& lod = lodSettings();
    const Node* node = animator.node();
    if (!lod.animation || !m_poseViewValid || animator.alwaysAnimate() || !node)
    {
        return true;
    }
    const Matrix4& world = node->worldMatrix();
    const vector3 at{world.m[12], world.m[13], world.m[14]};
    const float dx = at.x - m_drawCameraPos.x;
    const float dy = at.y - m_drawCameraPos.y;
    const float dz = at.z - m_drawCameraPos.z;
    const float far = std::sqrt(dx * dx + dy * dy + dz * dz);
    if (far <= lod.animationDistance * lod.bias)
    {
        return true;
    }
    if (far > lod.animationStopDistance * lod.bias)
    {
        return false;
    }
    // Between the two: only what the camera sees, and one update in a few. The node is a
    // point here, so the view is taken a character's size wider.
    constexpr float kReach = 4.f;
    const Matrix4& clip = m_poseViewProj;
    const float x = clip.m[0] * at.x + clip.m[4] * at.y + clip.m[8] * at.z + clip.m[12];
    const float y = clip.m[1] * at.x + clip.m[5] * at.y + clip.m[9] * at.z + clip.m[13];
    const float w = clip.m[3] * at.x + clip.m[7] * at.y + clip.m[11] * at.z + clip.m[15];
    if (w < -kReach || std::fabs(x) > w + kReach || std::fabs(y) > w + kReach)
    {
        return false;
    }
    // Each character on a frame of its own, so the work does not come all at once.
    const std::uint32_t phase = static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(&animator) >> 6);
    return (m_poseFrame + phase) % static_cast<std::uint32_t>(kAnimationLodStride) == 0;
}

void Scene::updateAnimation(float dt)
{
    ensureFrameLists();
    ++m_poseFrame;
    visitSnapshot(
        m_animatorScratch,
        m_lists.animators,
        m_structureVersion,
        m_removalVersion,
        [this]() -> const std::vector<Animator*>& {
            ensureFrameLists();
            return m_lists.animators;
        },
        [this, dt](Animator& animator) {
            animator.setPoseHeld(!posedThisUpdate(animator));
            animator.update(dt);
        });
}

namespace
{

// Gives a tile map's solid tiles to a Collider on its own node and its one-way tiles to
// one on a node under it ("One way"), as a mesh of boxes each: made when they are not
// there, and given again when the tiles or the map's collision change. A collider the
// scene file brought back (a mesh collider with no mesh of its own) is taken up again.
void syncTilemapCollision(Scene& scene, Tilemap& map)
{
    Node* node = map.node();
    const bool wanted = map.collision() != TilemapCollision::None;
    // Nothing to give: it is as it was given, or the map stops nothing and never did.
    if (!node || map.boundCollisionVersion() == map.collisionVersion() || (!wanted && map.boundCollisionVersion() == 0))
    {
        return;
    }
    // A map drawn in parts gives its boxes in the same pieces, so one changed tile makes one
    // piece again; a small one gives them whole.
    const int pieces = map.collisionPartCount();
    struct Boxes
    {
        const Mesh* whole = nullptr;
        std::vector<const Mesh*> parts;
        bool any = false;
    };
    const auto boxesOf = [&](bool oneWay) {
        Boxes boxes;
        if (pieces > 1)
        {
            boxes.parts.reserve(static_cast<std::size_t>(pieces));
            for (int i = 0; i < pieces; ++i)
            {
                const Mesh& part = oneWay ? map.oneWayPartMesh(i) : map.collisionPartMesh(i);
                boxes.parts.push_back(&part);
                boxes.any = boxes.any || part.indexCount() > 0;
            }
        }
        else
        {
            boxes.whole = oneWay ? &map.oneWayMesh() : &map.collisionMesh();
            boxes.any = boxes.whole->indexCount() > 0;
        }
        return boxes;
    };
    const auto mine = [](Node& from, const Mesh* mesh, bool& other) -> Collider* {
        other = false;
        for (const auto& object : from.objects())
        {
            Collider* collider = object ? object->asCollider() : nullptr;
            if (!collider)
            {
                other = other || (object && object->asCharacterController());
                continue;
            }
            if ((mesh && collider->collisionMesh() == mesh) ||
                (collider->shape() == ColliderShape::Mesh && collider->collisionMeshId().empty() && !collider->collisionMesh()))
            {
                return collider;
            }
            other = true;
        }
        return nullptr;
    };
    const auto give = [&](Node& to, Boxes boxes, bool oneWay) {
        bool other = false;
        Collider* collider = mine(to, boxes.whole, other);
        if (!collider && other)
        {
            // Its own collider, or a character: the map's tiles cannot be one more on it.
            if (wanted && boxes.any)
            {
                logError(
                    "Tilemap '%s': the node has a collider or a character of its own, so the map's solid tiles have none",
                    to.name().c_str());
            }
            return;
        }
        if (!collider && wanted && boxes.any)
        {
            collider = scene.addCollider(&to);
        }
        if (collider)
        {
            // One box for each run of tiles: a large map with many separate pieces gives
            // more triangles than a mesh that was authored may have.
            collider->setCollisionMeshLarge(true);
            if (boxes.whole)
            {
                collider->setCollisionMesh(std::string(), const_cast<Mesh*>(boxes.whole));
            }
            else
            {
                collider->setCollisionMeshParts(std::move(boxes.parts));
            }
            if (oneWay)
            {
                collider->setOneWay(true);
            }
        }
    };
    give(*node, boxesOf(false), false);
    Boxes oneWay = boxesOf(true);
    Node* platforms = nullptr;
    for (const auto& child : node->children())
    {
        platforms = child && child->name() == "One way" ? child.get() : platforms;
    }
    if (!platforms && wanted && oneWay.any)
    {
        platforms = scene.createEmptyNode(node, "One way");
    }
    if (platforms)
    {
        give(*platforms, std::move(oneWay), true);
    }
    map.setBoundCollisionVersion(map.collisionVersion());
    // What rested on the tiles that changed is asleep and would stay in the air: wake it.
    int x0 = 0;
    int y0 = 0;
    int x1 = 0;
    int y1 = 0;
    if (map.takeCollisionChange(x0, y0, x1, y1))
    {
        const float size = map.tileSize();
        const float depth = (map.collisionDepth() > 0.f ? map.collisionDepth() : size) * 0.5f + size;
        Aabb cells;
        cells.min = {static_cast<float>(x0 - 1) * size, static_cast<float>(y0 - 1) * size, -depth};
        cells.max = {static_cast<float>(x1 + 2) * size, static_cast<float>(y1 + 2) * size, depth};
        cells.empty = false;
        const Aabb world = transformAabb(node->worldMatrix(), cells);
        scene.physics().wakeBodiesInBox(world.min, world.max);
    }
}

void syncTilemapCollisionUnder(Scene& scene, Node& node)
{
    // By index: giving a map its collider adds to the lists walked.
    for (std::size_t i = 0; i < node.objects().size(); ++i)
    {
        if (Tilemap* map = node.objects()[i] ? node.objects()[i]->asTilemap() : nullptr)
        {
            syncTilemapCollision(scene, *map);
        }
    }
    for (std::size_t i = 0; i < node.children().size(); ++i)
    {
        if (node.children()[i])
        {
            syncTilemapCollisionUnder(scene, *node.children()[i]);
        }
    }
}

} // namespace

const std::vector<Wind*>& Scene::activeWinds() const
{
    ensureFrameLists();
    if (m_windsVersion != m_structureVersion)
    {
        m_winds.clear();
        for (NodeObject* object : m_lists.effects)
        {
            if (Wind* wind = object ? object->asWind() : nullptr)
            {
                m_winds.push_back(wind);
            }
        }
        m_windsVersion = m_structureVersion;
    }
    return m_winds;
}

vector3 Scene::windAt(const vector3& position) const
{
    vector3 push{};
    for (const Wind* wind : activeWinds())
    {
        push += wind->at(position);
    }
    return push;
}

TailFrame Scene::tailFrame()
{
    TailFrame frame;
    frame.scene = this;
    frame.physics = m_physicsEnabled ? &physics() : nullptr;
    if (m_givenView)
    {
        // Drawn by another scene's camera: that is the one that sees it, not one of its own.
        frame.hasCamera = true;
        frame.eye = m_givenEye;
        frame.view = extractFrustum(m_givenViewProj);
    }
    else if (const Camera* eye = camera())
    {
        frame.hasCamera = true;
        frame.eye = eye->worldPosition();
        frame.view = extractFrustum(eye->projectionMatrix() * eye->viewMatrix());
    }
    return frame;
}

// The waves the TailAnimators are updated in: one that moves a bone another one's chain hangs
// from, or that carries a collider or a target of another, goes before it.
void Scene::orderTails()
{
    const std::size_t count = m_tails.size();
    std::unordered_map<const Node*, std::size_t> mover;
    std::vector<const Node*> nodes;
    for (std::size_t i = 0; i < count; ++i)
    {
        nodes.clear();
        m_tails[i]->movedNodes(nodes);
        for (const Node* node : nodes)
        {
            mover.emplace(node, i);
        }
    }
    std::vector<std::vector<std::size_t>> after(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        nodes.clear();
        m_tails[i]->watchedNodes(nodes);
        for (const Node* watched : nodes)
        {
            for (const Node* above = watched; above; above = above->parent())
            {
                // Past its own bones: what it waits for is whoever moves what they hang from.
                const auto found = mover.find(above);
                if (found != mover.end() && found->second != i)
                {
                    after[i].push_back(found->second);
                    break;
                }
            }
        }
    }
    // How many are before each. Two that wait for one another go in the order of the tree.
    std::vector<int> wave(count, -1);
    std::vector<char> visiting(count, 0);
    const std::function<int(std::size_t)> waveOf = [&](std::size_t i) {
        if (wave[i] >= 0)
        {
            return wave[i];
        }
        if (visiting[i])
        {
            return -1;
        }
        visiting[i] = 1;
        int last = -1;
        for (const std::size_t other : after[i])
        {
            last = std::max(last, waveOf(other));
        }
        visiting[i] = 0;
        wave[i] = last + 1;
        return wave[i];
    };
    std::vector<std::size_t> order(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        waveOf(i);
        order[i] = i;
    }
    std::stable_sort(order.begin(), order.end(), [&wave](std::size_t a, std::size_t b) { return wave[a] < wave[b]; });
    std::vector<TailAnimator*> sorted;
    sorted.reserve(count);
    m_tailWaves.clear();
    for (std::size_t i = 0; i < count; ++i)
    {
        if (i == 0 || wave[order[i]] != wave[order[i - 1]])
        {
            m_tailWaves.push_back(0);
        }
        ++m_tailWaves.back();
        sorted.push_back(m_tails[order[i]]);
    }
    m_tails = std::move(sorted);
}

void Scene::updateTails(float dt)
{
    ensureFrameLists();
    for (Wind* wind : activeWinds())
    {
        wind->update(dt);
    }
    bool changed = m_tailsVersion != m_structureVersion;
    if (changed)
    {
        std::vector<TailAnimator*> now;
        for (NodeObject* object : m_lists.effects)
        {
            if (TailAnimator* tail = object ? object->asTailAnimator() : nullptr)
            {
                now.push_back(tail);
            }
        }
        // One that is not active any more gives the bones and the skin back to the animation.
        // It may be gone: only its address is used, until it is found in the tree again.
        std::vector<const TailAnimator*> stopped;
        for (const TailAnimator* before : m_tails)
        {
            if (std::find(now.begin(), now.end(), before) == now.end())
            {
                stopped.push_back(before);
            }
        }
        if (!stopped.empty() && m_root)
        {
            const std::function<void(Node&)> rest = [&](Node& node) {
                for (const auto& object : node.objects())
                {
                    TailAnimator* tail = object ? object->asTailAnimator() : nullptr;
                    const auto found = tail ? std::find(stopped.begin(), stopped.end(), tail) : stopped.end();
                    if (found != stopped.end())
                    {
                        stopped.erase(found);
                        tail->rest();
                    }
                }
                for (const auto& child : node.children())
                {
                    if (child && !stopped.empty())
                    {
                        rest(*child);
                    }
                }
            };
            rest(*m_root);
        }
        for (const TailAnimator* gone : stopped)
        {
            Animator::dropBonePoses(gone);
        }
        m_tails = std::move(now);
        m_tailsVersion = m_structureVersion;
    }
    if (m_tails.empty())
    {
        return;
    }
    for (TailAnimator* tail : m_tails)
    {
        changed = tail->refresh() || changed;
    }
    if (changed)
    {
        orderTails();
    }
    const TailFrame frame = tailFrame();
    if (frame.physics)
    {
        // The first query after bodies changed puts them in order, which one thread has to do.
        std::vector<CapsuleContact> none;
        frame.physics->capsuleContacts({0.f, -1.0e5f, 0.f}, {0.f, -1.0e5f, 0.f}, 0.001f, none);
    }
    std::vector<TailAnimator*> working;
    std::size_t first = 0;
    for (const std::size_t length : m_tailWaves)
    {
        working.clear();
        std::size_t bones = 0;
        for (std::size_t i = first; i < first + length; ++i)
        {
            if (m_tails[i]->prepare(dt, frame))
            {
                working.push_back(m_tails[i]);
                bones += static_cast<std::size_t>(m_tails[i]->simulatedBoneCount());
            }
        }
        first += length;
        if (working.empty())
        {
            continue;
        }
        // A few chains take less than waking the threads does.
        constexpr std::size_t kSpreadBones = 256;
        const std::uint32_t count = static_cast<std::uint32_t>(working.size());
        const std::uint32_t grain = bones < kSpreadBones ? count : std::max<std::uint32_t>(1, count / 64);
        parallelFor(count, grain, [&working](std::uint32_t begin, std::uint32_t end, unsigned) {
            for (std::uint32_t i = begin; i < end; ++i)
            {
                working[i]->simulate();
            }
        });
        for (TailAnimator* tail : working)
        {
            tail->apply();
        }
    }
}

void Scene::updateEffects(float dt)
{
    // The maps whose colliders are behind, each with the node that held it when it was walked.
    struct StaleMap
    {
        Tilemap* map = nullptr;
        Node* node = nullptr;
        std::uint32_t generation = 0;
    };
    std::vector<StaleMap> tileMaps;
    // The destructibles with an effect to begin or to give back, each with its node.
    struct Effects
    {
        Destructible* of = nullptr;
        Node* node = nullptr;
        std::uint32_t generation = 0;
    };
    std::vector<Effects> effects;
    // After updateAnimation, and only while the scene runs: they write the bones' places on
    // their nodes, which an editor would save with the scene. Before the rest: the spring
    // bones and what is attached to a bone read where it is, and a ragdoll writes over it.
    if (m_physicsStepping)
    {
        updateTails(dt);
    }
    ensureFrameLists();
    // Every agent as the others see it, where it stood before any of them moved.
    m_navAgents.clear();
    if (m_physicsStepping)
    {
        for (NodeObject* object : m_lists.effects)
        {
            const NavAgent* agent = object ? object->asNavAgent() : nullptr;
            const Node* owner = agent ? agent->node() : nullptr;
            if (!owner)
            {
                continue;
            }
            const Matrix4& world = owner->worldMatrix();
            NavObstacle circle;
            circle.position = vector3{world.m[12], world.m[13], world.m[14]};
            circle.velocity = agent->velocity();
            circle.radius = agent->radius();
            circle.owner = owner;
            m_navAgents.push_back(circle);
        }
    }
    visitSnapshot(
        m_effectScratch,
        m_lists.effects,
        m_structureVersion,
        m_removalVersion,
        [this]() -> const std::vector<NodeObject*>& {
            ensureFrameLists();
            return m_lists.effects;
        },
        [this, dt, &tileMaps, &effects](NodeObject& object) {
            Node* node = object.node();
            if (!node)
            {
                return;
            }
            if (ReactiveFog* fog = object.asReactiveFog())
            {
                fog->update(dt, node->worldMatrix(), &physics());
            }
            else if (SpringBones* springs = object.asSpringBones())
            {
                // After updateAnimation: the bones have this frame's pose.
                springs->update(dt);
            }
            else if (Ragdoll* ragdoll = object.asRagdoll())
            {
                // After the animation and the spring bones: what it writes is what is drawn.
                ragdoll->update(dt, m_physicsEnabled ? &physics() : nullptr, m_physicsStepping);
            }
            else if (Navigation* baked = object.asNavigation())
            {
                // Only while the world steps: the colliders it measures are in it then.
                if (m_physicsEnabled && m_physicsStepping)
                {
                    baked->update(physics(), node->worldMatrix());
                }
            }
            else if (NavAgent* agent = object.asNavAgent())
            {
                if (m_physicsStepping)
                {
                    CharacterController* character = nullptr;
                    for (const auto& other : node->objects())
                    {
                        character = other && other->asCharacterController() ? other->asCharacterController() : character;
                    }
                    agent->update(dt, navigationFor(agent->radius()), character, &m_navAgents, m_physicsEnabled ? &physics() : nullptr);
                }
            }
            else if (Swarm* swarm = object.asSwarm())
            {
                // Only while the scene runs: the editor shows its box, not its agents.
                if (m_physicsStepping)
                {
                    swarm->update(dt, node->worldMatrix(), m_physicsEnabled ? &physics() : nullptr);
                }
            }
            else if (Puppet* puppet = object.asPuppet())
            {
                // In the editor too, as its rig.
                puppet->update(dt, *node);
            }
            else if (ExpressionRig* rig = object.asExpressionRig())
            {
                // In the editor too: a face is set and looked at there.
                rig->update(dt, *node);
            }
            else if (LiquidSurface* water = object.asLiquidSurface())
            {
                // Only while the scene runs: the editor shows its rectangle, not the water.
                if (m_physicsStepping)
                {
                    water->update(dt, node->worldMatrix(), m_physicsEnabled ? &physics() : nullptr);
                }
            }
            else if (LiquidVolume* liquid = object.asLiquidVolume())
            {
                // Only while the scene runs: the editor shows its box, not the liquid.
                if (m_physicsStepping)
                {
                    liquid->update(dt, node->worldMatrix(), m_physicsEnabled ? &physics() : nullptr);
                }
            }
            else if (LiquidEmitter* tap = object.asLiquidEmitter())
            {
                // It pours into the volume on the nearest node above it, while the scene runs.
                for (Node* above = m_physicsStepping ? node->parent() : nullptr; above; above = above->parent())
                {
                    LiquidVolume* fed = nullptr;
                    for (const auto& other : above->objects())
                    {
                        fed = other && other->asLiquidVolume() ? other->asLiquidVolume() : fed;
                    }
                    if (fed)
                    {
                        tap->update(dt, node->worldMatrix(), *fed);
                        break;
                    }
                }
            }
            else if (SwarmSpawner* spawner = object.asSwarmSpawner())
            {
                // It feeds the swarm on the nearest node above it, while the scene runs.
                for (Node* above = m_physicsStepping ? node->parent() : nullptr; above; above = above->parent())
                {
                    Swarm* fed = nullptr;
                    for (const auto& other : above->objects())
                    {
                        fed = other && other->asSwarm() ? other->asSwarm() : fed;
                    }
                    if (fed)
                    {
                        spawner->update(dt, node->worldMatrix(), *fed);
                        break;
                    }
                }
            }
            else if (Cloth* cloth = object.asCloth())
            {
                // Only while the world steps: before that the cloth shows its rest shape.
                if (m_physicsEnabled && m_physicsStepping)
                {
                    cloth->update(dt, node->worldMatrix(), physics());
                }
            }
            else if (Rope* rope = object.asRope())
            {
                if (m_physicsEnabled && m_physicsStepping)
                {
                    vector3 end;
                    const bool pinned = ropeEndWorld(*rope, node->worldMatrix(), end);
                    rope->update(dt, node->worldMatrix(), pinned ? &end : nullptr, physics());
                }
            }
            else if (SoftBody* soft = object.asSoftBody())
            {
                if (m_physicsEnabled && m_physicsStepping)
                {
                    soft->update(*node, physics());
                }
                else
                {
                    soft->rest(*node);
                }
            }
            else if (ParticleEmitter* emitter = object.asParticleEmitter())
            {
                if (!m_particlesPaused)
                {
                    emitter->update(dt, node->worldMatrix());
                }
            }
            else if (Sprite* sprite = object.asSprite())
            {
                sprite->update(dt);
            }
            else if (Tilemap* map = object.asTilemap())
            {
                map->update(dt);
                // Its colliders are given after the walk: making one changes the lists walked.
                if (map->boundCollisionVersion() != map->collisionVersion() &&
                    (map->collision() != TilemapCollision::None || map->boundCollisionVersion() != 0))
                {
                    tileMaps.push_back({map, node, node->generation()});
                }
            }
            else if (Sound* sound = object.asSound())
            {
                sound->update(node->worldMatrix());
            }
            else if (Destructible* destructible = object.asDestructible())
            {
                destructible->update(*this, dt, m_physicsStepping);
                if (m_physicsStepping && destructible->effectsPending())
                {
                    effects.push_back({destructible, node, node->generation()});
                }
            }
            else if (VideoPlayer* player = object.asVideoPlayer())
            {
                // Only while the scene runs: the editor shows the first picture.
                if (m_physicsStepping)
                {
                    player->setHeld(m_videosHeld);
                    player->update(dt);
                }
            }
        });
    for (const StaleMap& stale : tileMaps)
    {
        // What was walked after a map may have destroyed its node, or taken the map off it
        // (the handler of a sprite's event): then there is no map to give colliders to.
        if (!isLive(stale.node, stale.generation))
        {
            continue;
        }
        bool held = false;
        for (const auto& object : stale.node->objects())
        {
            held = held || object.get() == stale.map;
        }
        if (held)
        {
            syncTilemapCollision(*this, *stale.map);
        }
    }
    for (const Effects& entry : effects)
    {
        // An effect is a node of a pool: it comes and goes here, with the walk done.
        if (!isLive(entry.node, entry.generation))
        {
            continue;
        }
        bool held = false;
        for (const auto& object : entry.node->objects())
        {
            held = held || object.get() == entry.of;
        }
        if (held)
        {
            entry.of->runEffects(*this, dt);
        }
    }
}

void Scene::submitRenderables(RenderSystem& renderSystem)
{
    ensureFrameLists();
    // Videos before any mesh: their textures are brought up to date and put on the
    // materials, which then stay as they are for the batch below.
    for (NodeObject* object : m_lists.effects)
    {
        VideoPlayer* player = object ? object->asVideoPlayer() : nullptr;
        if (player && player->node())
        {
            player->prepareDraw(renderSystem, *player->node());
        }
        // And the screens that show a camera: the picture they were last given.
        CameraScreen* screen = object ? object->asCameraScreen() : nullptr;
        if (screen && screen->node())
        {
            screen->prepareDraw(*screen->node());
        }
    }
    // Read-only: drawing queues work, it does not change the tree. The index walk and the
    // version check only guard against a draw that would.
    // The poses first. An Animator works out its palette when the first draw asks for it,
    // which would be in the loop below, one after another: here every Animator that poses
    // one skin is asked on the pool, and the loop finds the palettes made. An Animator is
    // only ever touched by one worker. One that poses meshes of several skins keeps a single
    // palette at a time, so it is left to the loop.
    {
        std::vector<std::pair<Animator*, const Mesh*>> poses;
        const std::uint32_t mask = renderSystem.cullingMask();
        for (GameObject* gameObject : m_lists.renderables)
        {
            if (!gameObject->node())
            {
                continue;
            }
            if (Animator* animator = gameObject->poseAnimator(mask))
            {
                poses.emplace_back(animator, gameObject->mesh());
            }
        }
        constexpr std::size_t kPoseSpread = 32;
        constexpr std::uint32_t kPoseGrain = 8;
        if (poses.size() >= kPoseSpread)
        {
            std::sort(poses.begin(), poses.end(), [](const auto& a, const auto& b) {
                return std::less<Animator*>()(a.first, b.first);
            });
            std::size_t kept = 0;
            for (std::size_t first = 0; first < poses.size();)
            {
                std::size_t end = first + 1;
                bool oneSkin = true;
                while (end < poses.size() && poses[end].first == poses[first].first)
                {
                    oneSkin = oneSkin && poses[end].second->skin() == poses[first].second->skin();
                    ++end;
                }
                if (oneSkin)
                {
                    poses[kept++] = poses[first];
                }
                first = end;
            }
            poses.resize(kept);
            if (poses.size() >= kPoseSpread)
            {
                parallelFor(
                    static_cast<std::uint32_t>(poses.size()),
                    kPoseGrain,
                    [&](std::uint32_t begin, std::uint32_t last, unsigned) {
                        for (std::uint32_t i = begin; i < last; ++i)
                        {
                            poses[i].first->skinPalette(*poses[i].second);
                        }
                    });
            }
        }
    }
    const std::uint64_t removals = m_removalVersion;
    // Nothing but drawMesh from here to the end of the loop, and nothing drawn changes: the
    // renderer may plan the meshes together (RenderSystem::beginMeshBatch).
    renderSystem.beginMeshBatch();
    for (std::size_t i = 0; i < m_lists.renderables.size() && m_removalVersion == removals; ++i)
    {
        GameObject* gameObject = m_lists.renderables[i];
        if (Node* node = gameObject->node())
        {
            gameObject->submit(renderSystem, node->worldMatrix());
        }
    }
    renderSystem.endMeshBatch();
}

namespace
{

// What a Cloth or a Rope is drawn with: the library material it names, the scene's
// untextured one when it names none or one the library lacks, and a plain white one in a
// scene that was never loaded and has neither.
const Material& softBodyMaterial(const Scene& scene, const std::string& id)
{
    if (!id.empty())
    {
        if (const Material* named = scene.material(id))
        {
            return *named;
        }
    }
    if (const Material* untextured = scene.untexturedMaterial())
    {
        return *untextured;
    }
    // The plain G-buffer shader: a material with none is not drawn.
    static const Material plain = []() {
        Material material;
        material.setShader("gbuffer");
        return material;
    }();
    return plain;
}

} // namespace

// A VirtualGeometry of the frame: its clusters go to the pass that draws them, or, when the
// renderer does not draw them or the mesh has none cooked, the mesh is drawn whole.
void Scene::submitVirtualGeometry(RenderSystem& renderSystem, VirtualGeometry& object, Node& node, bool drawn)
{
    if (object.meshId().empty() && !object.data())
    {
        return;
    }
    ensureVirtualData(object, node.name().c_str());

    const auto& ids = object.materialIds();
    const std::string none;
    const auto materialOf = [&](std::size_t slot) -> const Material* {
        if (slot < object.materials().size() && object.materials()[slot])
        {
            return object.materials()[slot];
        }
        const std::string& id = slot < ids.size() && !ids[slot].empty() ? ids[slot] : (ids.empty() ? none : ids[0]);
        return &softBodyMaterial(*this, id);
    };
    if (drawn && object.data())
    {
        const VirtualMeshData& data = *object.data();
        // Its shadow, from the coarse form: cast from outside the view too, as a mesh's is.
        if (object.castShadows())
        {
            if (const Mesh* proxy = virtualProxyMesh(object.data()))
            {
                // Pushed back along the light by what the coarse form stands out of the mesh:
                // it would otherwise shade the parts of the surface that lie under it.
                const Matrix4& world = node.worldMatrix();
                float scale = 0.f;
                for (int column = 0; column < 3; ++column)
                {
                    const float* c = &world.m[column * 4];
                    scale = std::max(scale, std::sqrt(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]));
                }
                const float push = data.proxyError * scale * kVirtualCasterPush;
                for (const SubMesh& part : proxy->subMeshes())
                {
                    const auto named = std::find(data.materials.begin(), data.materials.end(), part.material);
                    const std::size_t slot = named != data.materials.end() ? static_cast<std::size_t>(named - data.materials.begin()) : 0;
                    renderSystem.drawShadowCaster(
                        *proxy, *materialOf(slot), world, part.indexOffset, part.indexCount, push, object.dissolve(),
                        static_cast<float>(object.dissolveStyle()));
                }
            }
        }
        if (!data.bounds.empty && !renderSystem.boxInView(transformAabb(node.worldMatrix(), data.bounds)))
        {
            return;
        }
        std::vector<const Material*> materials;
        for (std::size_t slot = 0; slot < data.materials.size(); ++slot)
        {
            materials.push_back(materialOf(slot));
        }
        if (!m_virtualPass)
        {
            m_virtualPass = std::make_unique<VirtualGeometryPass>();
            m_virtualPass->setMemory(m_virtualMemoryMb * 1024u * 1024u);
            m_virtualPass->setMeshOcclusion(m_virtualMeshOcclusion);
            VirtualGeometryTarget first;
            m_virtualPass->begin(renderSystem.virtualGeometryTarget(first) && first.side);
        }
        if (object.dissolve() >= 1.f)
        {
            // Dissolved away.
            return;
        }
        VirtualInstanceEffects effects;
        effects.dissolve = object.dissolve();
        effects.dissolveStyle = static_cast<float>(object.dissolveStyle());
        effects.dissolveEdge = object.dissolveEdgeColor();
        dissolveSweepBounds(data.bounds, effects.sweepMinY, effects.sweepHeight);
        effects.highlight = object.highlight();
        effects.highlightColor = object.highlightColor();
        effects.outline = object.outline();
        effects.outlineColor = object.outlineColor();
        m_virtualPass->add(
            object.data(), node.worldMatrix(), materials.data(), static_cast<std::uint32_t>(materials.size()), object.pixelError(), &object,
            &effects);
        // The ink line of the Soft toon style, as a mesh has it (planMeshDraw): the back
        // faces pushed out past the silhouette, here those of the coarse form.
        // (The scene's own style and settings: a renderer in another module keeps its copy.)
        if (m_visualStyle == VisualStyleId::SoftToon)
        {
            const Mesh* proxy = virtualProxyMesh(object.data());
            const SoftToonSettings toon = sanitizeSoftToon(m_lighting.softToon);
            for (std::size_t index = 0; proxy && index < proxy->subMeshes().size(); ++index)
            {
                const SubMesh& part = proxy->subMeshes()[index];
                const auto named = std::find(data.materials.begin(), data.materials.end(), part.material);
                const Material& material = *materialOf(named != data.materials.end() ? static_cast<std::size_t>(named - data.materials.begin()) : 0);
                const float width = toon.line * std::min(std::max(material.roughness(), 0.f), 1.f) * material.lineWidth();
                // A material drawn as a cel, closed and whole: what a mesh's line asks for.
                if (material.shader() != "gbuffer_toon" || material.cutout() || material.doubleSided() || width < kSoftToonLineMin)
                {
                    continue;
                }
                const vector3 tint = material.albedoColor();
                const float colour[4] = {tint.x * toon.ink.x, tint.y * toon.ink.y, tint.z * toon.ink.z, width};
                Texture* texture = material.albedo() ? material.albedo() : defaultWhiteTexture(renderSystem);
                renderSystem.drawTransparent(
                    *proxy, texture, node.worldMatrix(), part.indexOffset, part.indexCount, TransparentBlend::Alpha, colour, "outline_hull",
                    nullptr, 0, false, object.dissolve(), static_cast<float>(object.dissolveStyle()));
            }
        }
        return;
    }
    const Mesh* whole = object.meshId().empty() ? nullptr : mesh(object.meshId());
    if (!whole)
    {
        return;
    }
    // Drawn whole, it has what a mesh has, and casts or not as it was told. The renderer
    // takes the object of a mesh draw for a GameObject and reads the mesh's effects from it:
    // it is handed the one this keeps for that (VirtualGeometry::wholeObject), not this.
    const bool unshadowing = !object.castShadows();
    if (unshadowing)
    {
        renderSystem.setMeshShadowCasting(false);
    }
    const auto drawWhole = [&](std::size_t slot, std::uint32_t indexOffset, std::uint32_t indexCount) {
        renderSystem.drawMesh(
            *whole, *materialOf(slot), node.worldMatrix(), indexOffset, indexCount, nullptr, 0, object.wholeObject(),
            static_cast<std::uint32_t>(slot),
            object.dissolve(), static_cast<float>(object.dissolveStyle()), &object.dissolveEdgeColor(), object.highlight(),
            &object.highlightColor(), object.outline(), &object.outlineColor());
    };
    if (whole->subMeshes().empty())
    {
        drawWhole(0, 0, whole->indexCount());
    }
    for (std::size_t slot = 0; slot < whole->subMeshes().size(); ++slot)
    {
        const SubMesh& part = whole->subMeshes()[slot];
        drawWhole(slot, part.indexOffset, part.indexCount);
    }
    if (unshadowing)
    {
        renderSystem.setMeshShadowCasting(true);
    }
}

void Scene::submitEffects(RenderSystem& renderSystem)
{
    ensureFrameLists();
    VirtualGeometryTarget virtualTarget;
    const bool virtualDrawn = renderSystem.virtualGeometryTarget(virtualTarget);
    if (m_virtualPass)
    {
        // A frame of another camera that is not shown is not one its motion is measured from.
        m_virtualPass->begin(virtualDrawn && virtualTarget.side);
    }
    if (m_pieceBatches)
    {
        m_pieceBatches->begin();
    }
    if (m_lists.effects.empty())
    {
        if (m_pieceBatches)
        {
            m_pieceBatches->submit(renderSystem);
        }
        // What broke is still lying there when what it broke off is gone.
        if (m_rubbleSystem)
        {
            // Nothing stands any more: no floor holds a piece.
            if (m_rubbleFloorsSeen != 0)
            {
                m_rubbleSystem->setFloors({});
                m_rubbleFloorsSeen = 0;
            }
            m_rubbleSystem->submit(renderSystem, m_physicsEnabled ? &physics() : nullptr, [this](const std::string& id) { return &softBodyMaterial(*this, id); });
        }
        return;
    }
    vector3 rubbleLow;
    vector3 rubbleHigh;
    bool rubbleAny = false;
    // The destructibles that are drawn, and what says whether the blocks that stand of any
    // of them, or where one is, changed since the rubble was last given its floors.
    std::vector<const Destructible*> standing;
    std::uint64_t floorsNow = 0;
    // The lowest ground a destructible stands on: where rubble lies when nothing says more.
    float rubbleFloor = 0.f;
    bool rubbleFloorAny = false;
    Mesh* defaultQuad = defaultParticleQuad(renderSystem);
    Texture* defaultSprite = defaultParticleTexture(renderSystem);
    const std::uint64_t removals = m_removalVersion;
    for (std::size_t i = 0; i < m_lists.effects.size() && m_removalVersion == removals; ++i)
    {
        NodeObject& object = *m_lists.effects[i];
        Node* node = object.node();
        if (!node)
        {
            continue;
        }
        if (ParticleEmitter* emitter = object.asParticleEmitter())
        {
            if (m_particlesHidden)
            {
                continue;
            }
            if (emitter->lod().enabled)
            {
                const Matrix4& placed = node->worldMatrix();
                const vector3 away = vector3{placed.m[12], placed.m[13], placed.m[14]} - m_drawCameraPos;
                emitter->setLodCameraDistance(away.length());
            }
            Mesh* mesh = defaultQuad;
            if (!emitter->meshId().empty())
            {
                if (Mesh* selected = this->mesh(emitter->meshId()))
                {
                    mesh = selected;
                }
            }
            Texture* texture = defaultSprite;
            if (!emitter->textureFile().empty())
            {
                if (Texture* selected = ensureFileTexture(emitter->textureFile(), renderSystem))
                {
                    texture = selected;
                }
            }
            if (mesh)
            {
                const std::string& secondFile = emitter->secondTexture().file;
                emitter->setSecondTextureHandle(
                    secondFile.empty() ? nullptr : ensureFileTexture(secondFile, renderSystem));
                emitter->submit(renderSystem, *mesh, texture, m_drawView, node->worldMatrix());
            }
        }
        else if (Puppet* puppet = object.asPuppet())
        {
            // Not repeated and with no mips: the pieces sit side by side in the atlas.
            if (!puppet->textureFile().empty())
            {
                if (Texture* atlas = ensureFileTexture(puppet->textureFile(), renderSystem, GpuSamplerMode::ClampLinear))
                {
                    puppet->submit(renderSystem, atlas, node->worldMatrix());
                }
            }
            else if (puppet->asset() && puppet->asset()->hasShapes())
            {
                // Shapes alone: no atlas, and white is all they need of one.
                puppet->submit(renderSystem, defaultWhiteTexture(renderSystem), node->worldMatrix());
            }
        }
        else if (Sprite* sprite = object.asSprite())
        {
            Texture* texture = defaultSprite;
            if (!sprite->textureFile().empty())
            {
                const GpuSamplerMode sampler =
                    sprite->crisp() ? GpuSamplerMode::ClampNearest : GpuSamplerMode::RepeatMipLinear;
                if (Texture* selected = ensureFileTexture(sprite->textureFile(), renderSystem, sampler))
                {
                    texture = selected;
                }
            }
            sprite->submit(renderSystem, texture, m_drawView);
        }
        else if (Tilemap* map = object.asTilemap())
        {
            Texture* texture = defaultSprite;
            if (!map->textureFile().empty())
            {
                const GpuSamplerMode sampler =
                    map->crisp() ? GpuSamplerMode::ClampNearest : GpuSamplerMode::RepeatMipLinear;
                if (Texture* selected = ensureFileTexture(map->textureFile(), renderSystem, sampler))
                {
                    texture = selected;
                }
            }
            map->submit(renderSystem, texture);
        }
        else if (LineRenderer* line = object.asLineRenderer())
        {
            line->submit(
                renderSystem, defaultWhiteTexture(renderSystem), m_drawView, m_drawCameraPos, node->worldMatrix());
        }
        else if (ReactiveFog* fog = object.asReactiveFog())
        {
            // The editor draws without updating: this builds the grid and finds the ground so
            // the fog shows (at rest) while editing. A no-op once update has done it.
            fog->prepare(node->worldMatrix(), &physics());
            fog->submit(renderSystem, node->worldMatrix());
        }
        else if (Cloth* cloth = object.asCloth())
        {
            cloth->submit(renderSystem, softBodyMaterial(*this, cloth->materialId()), node->worldMatrix());
        }
        else if (LiquidSurface* water = object.asLiquidSurface())
        {
            water->submit(renderSystem);
        }
        else if (LiquidVolume* liquid = object.asLiquidVolume())
        {
            liquid->submit(renderSystem, softBodyMaterial(*this, liquid->materialId()));
        }
        else if (Swarm* swarm = object.asSwarm())
        {
            // The other models it is drawn as, each with its material or the swarm's.
            std::vector<SwarmModel> more;
            more.reserve(swarm->variants().size());
            for (const SwarmVariant& variant : swarm->variants())
            {
                more.push_back(
                    {mesh(variant.meshId), variant.materialId.empty() ? nullptr : &softBodyMaterial(*this, variant.materialId)});
            }
            swarm->submit(
                renderSystem,
                softBodyMaterial(*this, swarm->materialId()),
                swarm->meshId().empty() ? nullptr : mesh(swarm->meshId()),
                m_drawCameraPos,
                more);
        }
        else if (VirtualGeometry* virtualGeometry = object.asVirtualGeometry())
        {
            submitVirtualGeometry(renderSystem, *virtualGeometry, *node, virtualDrawn);
        }
        else if (object.asMeshInstances() || object.asDestructible())
        {
          // A list of copies, or one for each kind of piece of a destructible.
          Destructible* destructible = object.asDestructible();
          if (destructible)
          {
              // Its falling chunks, where they are between the last two physics ticks.
              destructible->placeChunksForDraw();
              if (m_rubbleFloors)
              {
                  // Which it is by its own number: another made where one was is another.
                  standing.push_back(destructible);
                  floorsNow = (floorsNow ^ (destructible->standingRevision() + node->worldRevision() * 0x9E3779B97F4A7C15ull +
                                            destructible->serial() * 0xC2B2AE3D27D4EB4Full)) *
                              0x100000001B3ull + 1u;
              }
              // Where the scene's rubble has to know the ground: round every destructible.
              vector3 middle;
              float reach = 0.f;
              if (destructible->worldBounds(middle, reach))
              {
                  const vector3 margin{reach + 20.f, reach + 5.f, reach + 20.f};
                  const vector3 low = middle - margin;
                  const vector3 high = middle + margin;
                  rubbleLow = rubbleAny ? vector3{std::min(rubbleLow.x, low.x), std::min(rubbleLow.y, low.y), std::min(rubbleLow.z, low.z)} : low;
                  rubbleHigh = rubbleAny ? vector3{std::max(rubbleHigh.x, high.x), std::max(rubbleHigh.y, high.y), std::max(rubbleHigh.z, high.z)} : high;
                  rubbleAny = true;
                  float stoodOn = 0.f;
                  if (destructible->groundLevel(stoodOn))
                  {
                      rubbleFloor = rubbleFloorAny ? std::min(rubbleFloor, stoodOn) : stoodOn;
                      rubbleFloorAny = true;
                  }
              }
          }
          if (destructible && destructible->source() == DestructibleSource::Cut)
          {
              // Cut from a mesh: the blocks that stand, in one mesh; and until it is built
              // (in the editor, which does not run it) the mesh it will be cut from, whole.
              const Mesh* standing = destructible->cutMesh();
              const Mesh* whole = standing || destructible->meshId().empty() ? nullptr : mesh(destructible->meshId());
              const Mesh* shown = standing ? standing : whole;
              const auto& ids = destructible->materialIds();
              const std::string none;
              const auto materialOf = [&](std::size_t slot) -> const Material& {
                  // The faces on the cuts have the inside material, or the first.
                  if (static_cast<int>(slot) == destructible->cutInsidePart())
                  {
                      const std::string& inside = destructible->insideMaterialId();
                      return softBodyMaterial(*this, !inside.empty() ? inside : (ids.empty() ? none : ids[0]));
                  }
                  return softBodyMaterial(*this, slot < ids.size() && !ids[slot].empty() ? ids[slot] : (ids.empty() ? none : ids[0]));
              };
              if (standing)
              {
                  // What stands, and each chunk where it is.
                  for (int run = 0; run < destructible->cutRunCount(); ++run)
                  {
                      for (int part = 0; part < destructible->cutPartCount(); ++part)
                      {
                          Matrix4 placed;
                          std::uint32_t offset = 0;
                          std::uint32_t count = 0;
                          if (destructible->cutRun(run, part, placed, offset, count))
                          {
                              renderSystem.drawMesh(*shown, materialOf(static_cast<std::size_t>(part)), placed, offset, count);
                          }
                      }
                  }
              }
              else if (whole && !destructible->built())
              {
                  if (whole->subMeshes().empty())
                  {
                      renderSystem.drawMesh(*whole, materialOf(0), node->worldMatrix(), 0, whole->indexCount());
                  }
                  for (std::size_t slot = 0; slot < whole->subMeshes().size(); ++slot)
                  {
                      const SubMesh& part = whole->subMeshes()[slot];
                      renderSystem.drawMesh(*whole, materialOf(slot), node->worldMatrix(), part.indexOffset, part.indexCount);
                  }
              }
          }
          const int lists = destructible ? destructible->drawKindCount() : 1;
          for (int list = 0; list < lists; ++list)
          {
            MeshInstances* copies = destructible ? destructible->drawKind(list) : object.asMeshInstances();
            const Mesh* drawn = !copies || copies->meshId().empty() ? nullptr : mesh(copies->meshId());
            if (drawn && copies->count() > 0)
            {
                // A part for each sub-mesh, with the material listed for it or the first.
                const auto& ids = copies->materialIds();
                const std::string none;
                const auto materialOf = [&](std::size_t slot) -> const Material* {
                    const std::string& id = slot < ids.size() && !ids[slot].empty() ? ids[slot] : (ids.empty() ? none : ids[0]);
                    return &softBodyMaterial(*this, id);
                };
                std::vector<MeshInstancesPart> parts;
                if (drawn->subMeshes().empty())
                {
                    parts.push_back({materialOf(0), 0, drawn->indexCount()});
                }
                for (std::size_t slot = 0; slot < drawn->subMeshes().size(); ++slot)
                {
                    const SubMesh& part = drawn->subMeshes()[slot];
                    parts.push_back({materialOf(slot), part.indexOffset, part.indexCount});
                }
                if (destructible)
                {
                    // With the same pieces of every other destructible, as one list.
                    if (!m_pieceBatches)
                    {
                        m_pieceBatches = std::make_unique<InstanceBatches>();
                        m_pieceBatches->begin();
                    }
                    m_pieceBatches->add(*drawn, parts.data(), static_cast<int>(parts.size()), *copies, node->worldMatrix());
                }
                else
                {
                    copies->submit(
                        renderSystem,
                        *drawn,
                        parts.data(),
                        static_cast<int>(parts.size()),
                        node->worldMatrix(),
                        node->worldRevision());
                }
            }
          }
        }
        else if (Rope* rope = object.asRope())
        {
            vector3 end;
            const bool pinned = ropeEndWorld(*rope, node->worldMatrix(), end);
            rope->submit(
                renderSystem,
                softBodyMaterial(*this, rope->materialId()),
                node->worldMatrix(),
                pinned ? &end : nullptr);
        }
    }
    if (m_pieceBatches)
    {
        m_pieceBatches->submit(renderSystem);
    }
    if (rubbleAny || m_rubbleSystem)
    {
        Rubble& all = rubble();
        if (rubbleAny)
        {
            all.setRegion(rubbleLow, rubbleHigh);
        }
        if (rubbleFloorAny)
        {
            all.setFloor(rubbleFloor);
        }
        // The floors of what still stands, given again when what stands has changed: rubble
        // comes to rest on them, and falls from one that is gone. While blocks go one after
        // another, as a building does that comes down, not at every one of them: the first
        // at once, and then ten times a second.
        constexpr float kFloorsEvery = 0.1f;
        if (floorsNow != m_rubbleFloorsSeen && (m_rubbleFloorsSince >= kFloorsEvery || m_rubbleFloorsSeen == 0 || floorsNow == 0))
        {
            m_rubbleFloorsSince = 0.f;
            std::vector<RubbleFloor> floors;
            for (const Destructible* destructible : standing)
            {
                destructible->standingTops(floors);
            }
            all.setFloors(std::move(floors));
            m_rubbleFloorsSeen = floorsNow;
        }
        all.submit(renderSystem, m_physicsEnabled ? &physics() : nullptr, [this](const std::string& id) { return &softBodyMaterial(*this, id); });
    }
    if (m_virtualPass && virtualDrawn && !m_virtualPass->empty())
    {
        m_virtualPass->submit(renderSystem, virtualTarget, m_drawCameraPos);
    }
}

void Scene::update(float dt)
{
    // The pool root exists before any update runs, so creating it never lands mid-loop.
    ensurePoolRoot();
    if (dt > 0.f && m_rubbleFloorsSince < 1.0e8f)
    {
        m_rubbleFloorsSince += dt;
    }
    // Rubble falls while the scene runs, and its heap, when it is ground, is made the
    // physics world's here: between steps, with every node where the last step left it.
    if (m_rubbleSystem && m_physicsStepping)
    {
        m_rubbleSystem->update(dt);
        m_rubbleSystem->settleHeap(m_physicsEnabled ? &physics() : nullptr, m_root.get());
        // Where the heap's ground went lower or away, the chunks of a destructible that lie
        // on it fall again: they lie as part of a body that stands still, which no waking
        // reaches. Only while the scene's physics is on: with it off nothing falls. A
        // destructible whose node is off keeps the box for when it is on again.
        std::vector<std::pair<vector3, vector3>> lowered;
        if (m_rubbleSystem->takeHeapLowered(lowered) && m_root && m_physicsEnabled)
        {
            const std::function<void(Node&)> wake = [&](Node& node) {
                for (const auto& object : node.objects())
                {
                    Destructible* destructible = object ? object->asDestructible() : nullptr;
                    for (std::size_t box = 0; destructible && box < lowered.size(); ++box)
                    {
                        destructible->wakeChunks(lowered[box].first, lowered[box].second);
                    }
                }
                for (const auto& child : node.children())
                {
                    if (child)
                    {
                        wake(*child);
                    }
                }
            };
            wake(*m_root);
        }
    }
    // A dungeon that builds itself when the scene starts, before anything is updated in
    // it. Looked for again only when nodes came or went.
    if (m_physicsStepping && m_dungeonsSeen != m_structureVersion)
    {
        ensureFrameLists();
        std::vector<DungeonBuilder*> starting;
        for (NodeObject* object : m_lists.effects)
        {
            DungeonBuilder* builder = object ? object->asDungeonBuilder() : nullptr;
            if (builder && builder->takeStart())
            {
                starting.push_back(builder);
            }
        }
        for (DungeonBuilder* builder : starting)
        {
            if (!builder->generate(*this))
            {
                logError("DungeonBuilder: %s", builder->error().c_str());
            }
        }
        // A city that builds itself the same way.
        std::vector<CityBuilder*> cities;
        for (NodeObject* object : m_lists.effects)
        {
            CityBuilder* city = object ? object->asCityBuilder() : nullptr;
            if (city && city->takeStart())
            {
                cities.push_back(city);
            }
        }
        for (CityBuilder* city : cities)
        {
            if (!city->generate(*this))
            {
                logError("CityBuilder: %s", city->error().c_str());
            }
        }
        m_dungeonsSeen = m_structureVersion;
    }
    updateAnimation(dt);
    updateEffects(dt);
    if (!m_externalPhysicsStep && m_physics && m_root)
    {
        m_physics->step(dt, *m_root, m_physicsEnabled && m_physicsStepping);
    }
}

void Scene::appendLights(std::vector<LightData>& lights) const
{
    ensureFrameLists();
    lights.reserve(lights.size() + m_lists.lights.size());
    for (const Light* light : m_lists.lights)
    {
        if (const Node* node = light->node())
        {
            lights.push_back(worldLight(*light, node->worldMatrix()));
        }
    }
}

void Scene::appendLights(std::vector<LightData>& lights, std::vector<std::uint64_t>& keys) const
{
    ensureFrameLists();
    lights.reserve(lights.size() + m_lists.lights.size());
    keys.reserve(keys.size() + m_lists.lights.size());
    for (const Light* light : m_lists.lights)
    {
        if (const Node* node = light->node())
        {
            lights.push_back(worldLight(*light, node->worldMatrix()));
            // The address is stable while the light lives, which is all the sticky cut needs.
            keys.push_back(static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(light)));
        }
    }
}

void Scene::submitGeometry(
    RenderSystem& renderSystem, const Matrix4& view, const vector3& cameraPosition, const Matrix4* projection)
{
    m_renderSystem = &renderSystem;
    m_drawView = view;
    m_drawCameraPos = cameraPosition;
    m_givenView = projection != nullptr;
    if (projection)
    {
        m_givenViewProj = (*projection) * view;
        m_givenEye = cameraPosition;
    }
    if (!m_root)
    {
        return;
    }
    submitRenderables(renderSystem);
    submitEffects(renderSystem);
}

void unbindColliders(PhysicsWorld& physics, Node& node);
void bindColliders(PhysicsWorld& physics, Node& node);

void Scene::attachToSharedPhysics(PhysicsWorld& shared)
{
    const bool sameWorld = (m_physics && &shared == m_physics.get()) || m_sharedPhysics == &shared;
    if (!sameWorld)
    {
        if (m_physics && m_root)
        {
            unbindColliders(*m_physics, *m_root);
        }
        m_sharedPhysics = &shared;
    }
    m_externalPhysicsStep = true;
    // Bind before return. The joined step stays where it is.
    if (m_root && m_physicsEnabled && m_physicsStepping)
    {
        bindColliders(shared, *m_root);
    }
}

void Scene::dropJoinedBodies()
{
    // A guest stores the startup world in m_sharedPhysics. The startup scene is
    // joined to its own world, so that pointer stays null and the bodies live in m_physics.
    PhysicsWorld* world = m_sharedPhysics;
    if (!world && m_externalPhysicsStep)
    {
        world = m_physics.get();
    }
    if (!world || !m_root)
    {
        return;
    }
    unbindColliders(*world, *m_root);
    // The heap of its rubble is ground in that world too, and leaves it with them.
    if (m_rubbleSystem)
    {
        m_rubbleSystem->leaveWorld();
    }
}

void Scene::detachFromSharedPhysics()
{
    // A scene that stops being simulated takes the ground of its rubble's heap out of the
    // world with its bodies: left there, the other scenes would stand on a heap that
    // nothing draws.
    if (m_rubbleSystem && (m_sharedPhysics || m_externalPhysicsStep))
    {
        m_rubbleSystem->leaveWorld();
    }
    if (m_sharedPhysics)
    {
        if (m_root)
        {
            unbindColliders(*m_sharedPhysics, *m_root);
        }
        m_sharedPhysics = nullptr;
        m_externalPhysicsStep = false;
        return;
    }
    if (m_externalPhysicsStep && m_physics && m_root)
    {
        unbindColliders(*m_physics, *m_root);
    }
}

Texture* Scene::defaultParticleTexture(RenderSystem& renderSystem)
{
    if (!m_particleSprite)
    {
        Image image;
        renderSystem.makeSoftParticleImage(image);
        m_particleSprite = renderSystem.createTexture(image);
    }
    return m_particleSprite.get();
}

Texture* Scene::defaultWhiteTexture(RenderSystem& renderSystem)
{
    if (!m_whiteTexture)
    {
        Image image;
        image.width = 1;
        image.height = 1;
        image.format = PixelFormat::RGBA8Unorm;
        image.pixels = {255, 255, 255, 255};
        m_whiteTexture = renderSystem.createTexture(image, GpuSamplerMode::ClampLinear);
    }
    return m_whiteTexture.get();
}

Mesh* Scene::defaultParticleQuad(RenderSystem& renderSystem)
{
    if (!m_particleQuad)
    {
        m_particleQuad = std::make_unique<Mesh>();
        renderSystem.makeUnitQuadMesh(*m_particleQuad);
    }
    return m_particleQuad.get();
}

Texture* Scene::ensureFileTexture(const std::string& file, RenderSystem& renderSystem)
{
    return ensureFileTexture(file, renderSystem, GpuSamplerMode::RepeatMipLinear);
}

Texture* Scene::ensureFileTexture(const std::string& file, RenderSystem& renderSystem, GpuSamplerMode sampler)
{
    if (file.empty())
    {
        return nullptr;
    }
    if (sampler != GpuSamplerMode::ClampNearest)
    {
        sampler = GpuSamplerMode::RepeatMipLinear;
    }
    auto& cache = sampler == GpuSamplerMode::ClampNearest ? m_crispFileTextures : m_fileTextures;
    auto it = cache.find(file);
    if (it != cache.end())
    {
        // A null entry is a remembered failure. Sprites and emitters ask every frame;
        // retrying would read the disk each time. invalidateFileTexture clears it.
        return it->second;
    }
    auto path = pathFromUtf8(file);
    if (path.is_relative())
    {
        path = m_sourcePath.parent_path() / path;
    }
    Image image;
    if (!loadImage(path, image, ColorSpace::sRGB))
    {
        cache.emplace(file, nullptr);
        return nullptr;
    }
    auto texture = renderSystem.createTexture(image, sampler);
    if (!texture)
    {
        cache.emplace(file, nullptr);
        return nullptr;
    }
    Texture* raw = texture.get();
    cache.emplace(file, raw);
    m_textures.push_back(std::move(texture));
    return raw;
}

void Scene::reloadSkyImage(RenderSystem& renderSystem)
{
    if (m_skyCube)
    {
        renderSystem.forgetTexture(m_skyCube.get());
        m_skyCube.reset();
    }
    m_skyCubeKey.clear();
    m_skyCubeInfo = SkyImageInfo{};
}

void Scene::applySkyImage(RenderSystem& renderSystem)
{
    const SkyImageSettings& picture = m_lighting.skyImage;
    const std::string files = picture.key();
    if (!m_lighting.sky.enabled || files.empty() || !renderSystem.supportsSkyImage())
    {
        // A sky switched off keeps its cube for when it comes back on.
        renderSystem.setSkyImage(nullptr, SkyImageInfo{});
        return;
    }
    // The files are relative to the scene's folder: the same names in another scene's
    // folder are other pictures.
    const std::filesystem::path folder = m_sourcePath.parent_path();
    const std::string key = pathToUtf8(folder) + "|" + files;
    if (key != m_skyCubeKey)
    {
        reloadSkyImage(renderSystem);
        m_skyCubeKey = key;
        const auto started = std::chrono::steady_clock::now();
        SkyCube cube;
        std::string error;
        if (!loadSkyCube(picture, folder, cube, &error))
        {
            logError("Sky picture: %s; the sky keeps its three colours", error.c_str());
        }
        else
        {
            m_skyCube = renderSystem.createSkyCube(cube.info, cube.pixels.data(), cube.pixels.size());
            if (!m_skyCube)
            {
                logError("Sky picture: the renderer could not make its %d x %d cube", cube.info.size, cube.info.size);
            }
            else
            {
                m_skyCubeInfo = cube.info;
                const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started);
                logInfo(
                    "Sky picture: %s, cube faces of %d texels, %d levels, %.0f ms",
                    picture.hasPanorama() ? picture.panorama.c_str() : "six faces",
                    cube.info.size,
                    cube.info.levels,
                    elapsed.count());
            }
        }
    }
    if (!m_skyCube)
    {
        renderSystem.setSkyImage(nullptr, SkyImageInfo{});
        return;
    }
    SkyImageInfo info = m_skyCubeInfo;
    info.rotation = picture.rotation;
    renderSystem.setSkyImage(m_skyCube.get(), info);
}

Texture* Scene::gradeTexture(RenderSystem& renderSystem)
{
    return gradeTableTexture(m_lighting.grade.lut, renderSystem);
}

Texture* Scene::gradeBlendTexture(RenderSystem& renderSystem)
{
    return gradeTableTexture(m_gradeBlend.lut, renderSystem);
}

Texture* Scene::gradeTableTexture(const std::string& file, RenderSystem& renderSystem)
{
    if (file.empty())
    {
        return nullptr;
    }
    const auto it = m_gradeTextures.find(file);
    if (it != m_gradeTextures.end())
    {
        // A null entry is a remembered failure: the frame asks every time.
        return it->second;
    }
    auto path = pathFromUtf8(file);
    if (path.is_relative())
    {
        path = m_sourcePath.parent_path() / path;
    }
    // Linear: the table holds the numbers the picture is to become, not colours to decode.
    Image image;
    if (!loadImage(path, image, ColorSpace::Linear))
    {
        logError("Colour grade: could not read '%s'", file.c_str());
        m_gradeTextures.emplace(file, nullptr);
        return nullptr;
    }
    if (gradeLutLattice(image.width, image.height) == 0)
    {
        logError(
            "Colour grade: '%s' is %d x %d, not a strip of N slices of N x N (256 x 16, 1024 x 32)",
            file.c_str(),
            image.width,
            image.height);
        m_gradeTextures.emplace(file, nullptr);
        return nullptr;
    }
    auto texture = renderSystem.createTexture(image, GpuSamplerMode::ClampLinear);
    if (!texture)
    {
        m_gradeTextures.emplace(file, nullptr);
        return nullptr;
    }
    Texture* raw = texture.get();
    m_gradeTextures.emplace(file, raw);
    m_textures.push_back(std::move(texture));
    return raw;
}

namespace
{

bool materialUsesTexture(const Material* material, const Texture* texture)
{
    return material && material->usesTexture(texture);
}

// Raw Texture* holders below the scene root: GO material clones and terrain layers.
bool treeUsesTexture(const Node& node, const Texture* texture)
{
    for (const auto& object : node.objects())
    {
        if (!object)
        {
            continue;
        }
        if (const GameObject* gameObject = object->asGameObject())
        {
            for (std::size_t i = 0; i < gameObject->materialInstanceCount(); ++i)
            {
                if (materialUsesTexture(gameObject->materialInstance(i), texture))
                {
                    return true;
                }
            }
        }
        if (const Terrain* terrain = object->asTerrain())
        {
            if (materialUsesTexture(terrain->material(), texture))
            {
                return true;
            }
            for (int i = 0; i < Terrain::kLayerCount; ++i)
            {
                if (terrain->layerAlbedo(i) == texture)
                {
                    return true;
                }
            }
        }
    }
    for (const auto& child : node.children())
    {
        if (child && treeUsesTexture(*child, texture))
        {
            return true;
        }
    }
    return false;
}

} // namespace

void Scene::invalidateFileTexture(const std::string& file)
{
    Texture* released[2] = {nullptr, nullptr};
    for (auto* cache : {&m_fileTextures, &m_crispFileTextures})
    {
        auto it = cache->find(file);
        if (it == cache->end())
        {
            continue;
        }
        released[cache == &m_fileTextures ? 0 : 1] = it->second;
        cache->erase(it);
    }

    // The next ensureFileTexture loads a fresh texture. Free the old one unless some
    // material, GO clone or terrain still points at it; that holder keeps it until unload.
    bool waited = false;
    for (Texture* texture : released)
    {
        if (!texture || !m_renderSystem)
        {
            continue;
        }
        bool used = false;
        for (const auto& material : m_materials)
        {
            if (materialUsesTexture(material.get(), texture))
            {
                used = true;
                break;
            }
        }
        if (used || (m_root && treeUsesTexture(*m_root, texture)))
        {
            continue;
        }
        if (!waited)
        {
            // An in-flight frame may still sample it (Vulkan).
            m_renderSystem->waitIdle();
            waited = true;
        }
        m_renderSystem->forgetTexture(texture);
        m_textures.erase(
            std::remove_if(
                m_textures.begin(),
                m_textures.end(),
                [texture](const std::unique_ptr<Texture>& owned) { return owned.get() == texture; }),
            m_textures.end());
    }
}

void unbindColliders(PhysicsWorld& physics, Node& node)
{
    for (const auto& object : node.objects())
    {
        if (Collider* collider = object ? object->asCollider() : nullptr)
        {
            physics.unbind(*collider);
        }
        if (CharacterController* character = object ? object->asCharacterController() : nullptr)
        {
            physics.unbind(*character);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            unbindColliders(physics, *child);
        }
    }
}

void bindColliders(PhysicsWorld& physics, Node& node)
{
    if (!node.active())
    {
        return;
    }
    for (const auto& object : node.objects())
    {
        if (Collider* collider = object ? object->asCollider() : nullptr)
        {
            physics.bind(*collider);
        }
        if (CharacterController* character = object ? object->asCharacterController() : nullptr)
        {
            physics.bind(*character);
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            bindColliders(physics, *child);
        }
    }
}

void Scene::rememberNode(Node* node)
{
    if (node)
    {
        m_liveNodes[node] = node->generation();
        noteStructureChanged();
    }
}

void Scene::forgetNode(Node* node)
{
    if (!node)
    {
        return;
    }
    noteObjectsRemoved();
    if (m_onDemand)
    {
        for (const auto& object : node->objects())
        {
            forgetOnDemand(object ? object->asGameObject() : nullptr);
        }
    }
    if (node == m_poolRoot)
    {
        m_poolRoot = nullptr;
    }
    const auto entry = m_poolEntries.find(node);
    if (entry != m_poolEntries.end())
    {
        const auto pool = m_pools.find(entry->second.prefabId);
        if (pool != m_pools.end())
        {
            std::vector<Node*>& nodes = pool->second.nodes;
            nodes.erase(std::remove(nodes.begin(), nodes.end(), node), nodes.end());
        }
        m_poolEntries.erase(entry);
    }
    m_liveNodes.erase(node);
    m_runtimeNodes.erase(node);
}

void Scene::noteRuntimeNode(Node* node)
{
    if (node)
    {
        m_runtimeNodes.insert(node);
    }
}

bool Scene::isRuntimeNode(const Node* node) const
{
    return node && m_runtimeNodes.find(const_cast<Node*>(node)) != m_runtimeNodes.end();
}

void Scene::clearPools()
{
    m_pools.clear();
    m_poolEntries.clear();
    m_poolRoot = nullptr;
}

Node* Scene::ensurePoolRoot()
{
    if (m_poolRoot && isLive(m_poolRoot, m_poolRoot->generation()))
    {
        return m_poolRoot;
    }
    m_poolRoot = nullptr;
    if (!m_root)
    {
        return nullptr;
    }
    auto node = std::make_unique<Node>();
    node->setName("Pool");
    node->setActive(false);
    Node* raw = m_root->addChild(std::move(node));
    if (!raw)
    {
        return nullptr;
    }
    noteRuntimeNode(raw);
    m_poolRoot = raw;
    return raw;
}

void Scene::sweepPool(PrefabPool& pool)
{
    std::vector<Node*> kept;
    kept.reserve(pool.nodes.size());
    for (Node* node : pool.nodes)
    {
        const auto entry = m_poolEntries.find(node);
        if (!node || entry == m_poolEntries.end() || !isLive(node, entry->second.generation))
        {
            if (node)
            {
                m_poolEntries.erase(node);
            }
            continue;
        }
        kept.push_back(node);
    }
    pool.nodes.swap(kept);
}

Node* Scene::createPooled(const std::string& prefabId)
{
    ensurePrefabsLoaded();
    const PrefabRecord* record = findPrefab(prefabId);
    if (!record)
    {
        return nullptr;
    }
    const nlohmann::json& json = cachedPrefabJson(record->file);
    if (!json.is_object() || prefabIsUi(json))
    {
        return nullptr;
    }
    Node* pool = ensurePoolRoot();
    if (!pool)
    {
        return nullptr;
    }
    Node* created = instantiate(prefabId, pool, vector3{0.f, 0.f, 0.f}, false);
    if (!created)
    {
        return nullptr;
    }
    noteRuntimeNode(created);
    PoolEntry entry;
    entry.prefabId = prefabId;
    entry.free = true;
    entry.generation = created->generation();
    entry.fileScale = created->scale();
    entry.fileRotation = created->rotation();
    m_poolEntries.emplace(created, std::move(entry));
    m_pools[prefabId].nodes.push_back(created);
    return created;
}

Node* Scene::acquire(
    const std::string& prefabId,
    Node* parent,
    const vector3& position,
    const vector3* worldEulerDegrees)
{
    if (prefabId.empty() || !m_root)
    {
        return nullptr;
    }
    PrefabPool& pool = m_pools[prefabId];
    sweepPool(pool);
    Node* chosen = nullptr;
    for (Node* node : pool.nodes)
    {
        const auto entry = m_poolEntries.find(node);
        if (entry != m_poolEntries.end() && entry->second.free)
        {
            chosen = node;
            break;
        }
    }
    if (!chosen)
    {
        const int have = static_cast<int>(pool.nodes.size());
        if (pool.limit > 0 && have >= pool.limit)
        {
            return nullptr;
        }
        chosen = createPooled(prefabId);
        if (!chosen)
        {
            return nullptr;
        }
    }
    Node* owner = parent ? parent : m_root.get();
    auto entry = m_poolEntries.find(chosen);
    if (!owner || entry == m_poolEntries.end())
    {
        return nullptr;
    }
    entry->second.free = false;
    if (chosen->parent() != owner)
    {
        std::unique_ptr<Node> owned = chosen->parent() ? chosen->parent()->removeChild(chosen) : nullptr;
        if (!owned || !owner->addChild(std::move(owned)))
        {
            if (owned && m_poolRoot)
            {
                m_poolRoot->addChild(std::move(owned));
            }
            const auto still = m_poolEntries.find(chosen);
            if (still != m_poolEntries.end())
            {
                still->second.free = true;
            }
            return nullptr;
        }
        entry = m_poolEntries.find(chosen);
        if (entry == m_poolEntries.end())
        {
            return nullptr;
        }
    }
    chosen->setScale(entry->second.fileScale);
    chosen->setRotation(entry->second.fileRotation);
    applyPrefabWorldPose(*chosen, &position, worldEulerDegrees);
    chosen->setActive(true);
    restartPooledEmitters(*chosen);
    return chosen;
}

void Scene::release(Node* node)
{
    if (!node)
    {
        return;
    }
    const auto entry = m_poolEntries.find(node);
    if (entry == m_poolEntries.end() || entry->second.free)
    {
        return;
    }
    if (!m_poolRoot || !isLive(m_poolRoot, m_poolRoot->generation()))
    {
        return;
    }
    const std::uint32_t generation = entry->second.generation;
    entry->second.free = true;
    node->setActive(false);
    if (m_poolEntries.find(node) == m_poolEntries.end() || !isLive(node, generation))
    {
        return;
    }
    if (!m_poolRoot || !isLive(m_poolRoot, m_poolRoot->generation()) || node->parent() == m_poolRoot)
    {
        return;
    }
    if (!node->parent())
    {
        return;
    }
    std::unique_ptr<Node> owned = node->parent()->removeChild(node);
    if (owned)
    {
        m_poolRoot->addChild(std::move(owned));
    }
}

void Scene::warm(const std::string& prefabId, int count)
{
    if (prefabId.empty() || count <= 0)
    {
        return;
    }
    PrefabPool& pool = m_pools[prefabId];
    sweepPool(pool);
    int have = static_cast<int>(pool.nodes.size());
    while (have < count)
    {
        if (pool.limit > 0 && have >= pool.limit)
        {
            break;
        }
        if (!createPooled(prefabId))
        {
            break;
        }
        ++have;
    }
}

void Scene::setPoolLimit(const std::string& prefabId, int limit)
{
    if (prefabId.empty())
    {
        return;
    }
    if (limit < 0)
    {
        limit = 0;
    }
    m_pools[prefabId].limit = limit;
}

int Scene::poolFree(const std::string& prefabId) const
{
    const auto pool = m_pools.find(prefabId);
    if (pool == m_pools.end())
    {
        return 0;
    }
    int count = 0;
    for (Node* node : pool->second.nodes)
    {
        const auto entry = m_poolEntries.find(node);
        if (entry != m_poolEntries.end() && entry->second.free && isLive(node, entry->second.generation))
        {
            ++count;
        }
    }
    return count;
}

int Scene::poolLive(const std::string& prefabId) const
{
    const auto pool = m_pools.find(prefabId);
    if (pool == m_pools.end())
    {
        return 0;
    }
    int count = 0;
    for (Node* node : pool->second.nodes)
    {
        const auto entry = m_poolEntries.find(node);
        if (entry != m_poolEntries.end() && !entry->second.free && isLive(node, entry->second.generation))
        {
            ++count;
        }
    }
    return count;
}

int Scene::poolLimit(const std::string& prefabId) const
{
    const auto pool = m_pools.find(prefabId);
    return pool == m_pools.end() ? 0 : pool->second.limit;
}

nlohmann::json Scene::scenePoolsJson() const
{
    nlohmann::json pools = nlohmann::json::array();
    for (const ScenePoolDesc& desc : m_scenePools)
    {
        nlohmann::json entry = nlohmann::json::object();
        entry["prefab"] = desc.prefab;
        entry["warm"] = desc.warm;
        entry["limit"] = desc.limit;
        pools.push_back(std::move(entry));
    }
    return pools;
}

void Scene::setScenePools(std::vector<ScenePoolDesc> pools)
{
    std::vector<ScenePoolDesc> next;
    next.reserve(pools.size());
    for (ScenePoolDesc& desc : pools)
    {
        if (desc.prefab.empty())
        {
            continue;
        }
        if (desc.warm < 0)
        {
            desc.warm = 0;
        }
        if (desc.limit < 0)
        {
            desc.limit = 0;
        }
        bool replaced = false;
        for (ScenePoolDesc& have : next)
        {
            if (have.prefab == desc.prefab)
            {
                have.warm = desc.warm;
                have.limit = desc.limit;
                replaced = true;
                break;
            }
        }
        if (!replaced)
        {
            next.push_back(std::move(desc));
        }
    }
    m_scenePools = std::move(next);
}

void Scene::setScenePool(const std::string& prefabId, int warm, int limit)
{
    if (prefabId.empty())
    {
        return;
    }
    if (warm < 0)
    {
        warm = 0;
    }
    if (limit < 0)
    {
        limit = 0;
    }
    for (ScenePoolDesc& desc : m_scenePools)
    {
        if (desc.prefab == prefabId)
        {
            desc.warm = warm;
            desc.limit = limit;
            return;
        }
    }
    m_scenePools.push_back(ScenePoolDesc{prefabId, warm, limit});
}

void Scene::clearScenePools()
{
    m_scenePools.clear();
}

void Scene::applyScenePools()
{
    for (const ScenePoolDesc& desc : m_scenePools)
    {
        setPoolLimit(desc.prefab, desc.limit);
        if (desc.warm > 0)
        {
            warm(desc.prefab, desc.warm);
        }
    }
}

bool Scene::isLive(const Node* node, std::uint32_t generation) const
{
    if (!node)
    {
        return false;
    }
    const auto it = m_liveNodes.find(const_cast<Node*>(node));
    return it != m_liveNodes.end() && it->second == generation;
}

void Scene::syncSubtreeActivity(Node* node)
{
    if (!node)
    {
        return;
    }
    const bool on = node->activeInHierarchy();
    // Disable while the node is still under its live parent, then drop physics.
    if (!on && m_behaviourSystem)
    {
        m_behaviourSystem->noteHierarchy(node, false);
    }
    PhysicsWorld* world = boundPhysics();
    if (world)
    {
        for (const auto& object : node->objects())
        {
            if (!object)
            {
                continue;
            }
            if (Collider* collider = object->asCollider())
            {
                if (on)
                {
                    world->bind(*collider);
                }
                else
                {
                    world->suspend(*collider);
                }
            }
            if (CharacterController* character = object->asCharacterController())
            {
                if (on)
                {
                    world->bind(*character);
                }
                else
                {
                    world->suspend(*character);
                }
            }
        }
    }
    if (!on)
    {
        for (const auto& object : node->objects())
        {
            if (!object)
            {
                continue;
            }
            if (Sound* sound = object->asSound())
            {
                sound->stop();
            }
            if (VideoPlayer* player = object->asVideoPlayer())
            {
                player->setHeld(true);
            }
            if (ParticleEmitter* emitter = object->asParticleEmitter())
            {
                emitter->clearParticles();
            }
        }
    }
    if (on && m_behaviourSystem)
    {
        m_behaviourSystem->noteHierarchy(node, true);
        m_behaviourSystem->startNode(node);
    }
    for (const auto& child : node->children())
    {
        if (child)
        {
            syncSubtreeActivity(child.get());
        }
    }
}

void Scene::destroy(Node* node)
{
    if (!node || node == m_root.get())
    {
        return;
    }
    for (Node* queued : m_destroyNodes)
    {
        if (queued == node)
        {
            return;
        }
    }
    m_destroyNodes.push_back(node);
}

void Scene::destroy(ui::Widget* widget)
{
    if (!widget)
    {
        return;
    }
    for (ui::Widget* queued : m_destroyWidgets)
    {
        if (queued == widget)
        {
            return;
        }
    }
    m_destroyWidgets.push_back(widget);
}

void Scene::flushDestroyed()
{
    std::vector<Node*> nodes;
    nodes.swap(m_destroyNodes);
    const std::unordered_set<Node*> queued(nodes.begin(), nodes.end());
    for (Node* node : nodes)
    {
        if (m_liveNodes.find(node) == m_liveNodes.end())
        {
            continue;
        }
        bool ancestorQueued = false;
        for (Node* parent = node->parent(); parent; parent = parent->parent())
        {
            if (queued.find(parent) != queued.end())
            {
                ancestorQueued = true;
                break;
            }
        }
        if (!ancestorQueued)
        {
            destroyNode(node);
        }
    }
    std::vector<ui::Widget*> widgets;
    widgets.swap(m_destroyWidgets);
    if (!m_uiDocument || !m_uiCanvas)
    {
        return;
    }
    for (ui::Widget* widget : widgets)
    {
        if (!widget)
        {
            continue;
        }
        m_uiCanvas->panel().remove(widget);
        auto& runtime = m_uiDocument->runtimeWidgets;
        auto& descs = m_uiDocument->widgets;
        for (std::size_t i = 0; i < runtime.size(); ++i)
        {
            if (runtime[i].get() != widget)
            {
                continue;
            }
            // instantiate keeps widgets[i] and runtimeWidgets[i] as one pair. Both lists
            // are public, so only drop the description while that still holds. Erasing
            // by index from lists of different length would remove another widget's.
            if (descs.size() == runtime.size())
            {
                descs.erase(descs.begin() + static_cast<std::ptrdiff_t>(i));
            }
            else
            {
                logWarn(
                    "Scene::flushDestroyed: UI document has %zu descriptions for %zu widgets; "
                    "the destroyed widget's description was left in place",
                    descs.size(),
                    runtime.size());
            }
            runtime.erase(runtime.begin() + static_cast<std::ptrdiff_t>(i));
            break;
        }
    }
}

bool Scene::destroyNode(Node* node)
{
    if (!node || !m_root || node == m_root.get() || !node->parent())
    {
        return false;
    }
    if (m_mainCamera && nodeContainsCamera(*node, m_mainCamera))
    {
        m_mainCamera = nullptr;
    }
    if (PhysicsWorld* world = boundPhysics())
    {
        unbindColliders(*world, *node);
    }
    // onDestroy reads worldMatrix. removeChild clears the parent first, which
    // would make that pose local-only.
    if (m_behaviourSystem)
    {
        m_behaviourSystem->removeForSubtree(node);
    }
    return static_cast<bool>(node->parent()->removeChild(node));
}

bool nodeUnderRoot(const Node& node, const Node* root)
{
    if (!root)
    {
        return false;
    }
    for (const Node* current = &node; current; current = current->parent())
    {
        if (current == root)
        {
            return true;
        }
    }
    return false;
}

bool Scene::removeObject(NodeObject* object)
{
    if (!object || !m_root)
    {
        return false;
    }
    Node* node = object->node();
    if (!node || !nodeUnderRoot(*node, m_root.get()))
    {
        return false;
    }
    if (Terrain* terrain = object->asTerrain())
    {
        // Drop runtime companions before the Terrain (and its Mesh) go away.
        std::vector<NodeObject*> companions;
        for (const auto& candidate : node->objects())
        {
            if (!candidate || candidate.get() == object)
            {
                continue;
            }
            if (GameObject* go = candidate->asGameObject())
            {
                if (go->mesh() == terrain->mesh())
                {
                    companions.push_back(candidate.get());
                }
            }
            else if (Collider* collider = candidate->asCollider())
            {
                if (collider->shape() == ColliderShape::HeightField)
                {
                    companions.push_back(candidate.get());
                }
            }
        }
        for (NodeObject* companion : companions)
        {
            std::unique_ptr<NodeObject> dropped = node->detach(companion);
            (void)dropped;
        }
    }
    const bool clearMainCamera = m_mainCamera && object->asCamera() == m_mainCamera;
    std::unique_ptr<NodeObject> owned = node->detach(object);
    if (!owned)
    {
        return false;
    }
    if (clearMainCamera)
    {
        m_mainCamera = nullptr;
    }
    return true;
}

bool Scene::load(const std::filesystem::path& path, RenderSystem& renderSystem, float aspect)
{
    const auto resolved = resolveResourcePath(path);
    mh::JsonFile file(resolved);
    if (!file)
    {
        logError("Failed to open scene: %s", pathToUtf8(resolved).c_str());
        return false;
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        logError("Failed to parse scene %s: %s", pathToUtf8(resolved).c_str(), ex.what());
        return false;
    }

    return load(json, resolved, renderSystem, aspect);
}

void rebindLoadedTerrainLayers(Scene& scene, Node& node)
{
    for (const auto& object : node.objects())
    {
        if (Terrain* terrain = object ? object->asTerrain() : nullptr)
        {
            scene.resolveTerrainLayerTextures(*terrain);
            terrain->syncMaterial();
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            rebindLoadedTerrainLayers(scene, *child);
        }
    }
}

bool Scene::load(const nlohmann::json& json, const std::filesystem::path& sourcePath, RenderSystem& renderSystem, float aspect)
{
    // A player that fetches a scene's pack when the scene is first loaded does it here.
    files::prepareScene(sourcePath);
    // Do not clear the live BehaviourSystem until commit succeeds — a failed load must
    // leave existing motors intact. Attach new behaviours to a pending system instead.
    BehaviourSystem* const liveBehaviours = m_behaviourSystem;

    // Declared before PendingScene so on exception unwind pending destroys first (root →
    // removeForNode into pending.behaviours) and only then is the live pointer restored.
    struct BehaviourSystemRestore
    {
        Scene& scene;
        BehaviourSystem* live = nullptr;
        ~BehaviourSystemRestore() { scene.m_behaviourSystem = live; }
    } restore{*this, liveBehaviours};

    PendingScene pending;
    m_behaviourSystem = liveBehaviours ? &pending.behaviours : nullptr;

    {
        // onStart waits until the new root is committed. A failed load never starts them.
        struct DeferNodeStarts
        {
            bool previous = false;
            DeferNodeStarts()
                : previous(BehaviourSystem::exchangeDeferNodeStarts(true))
            {
            }
            ~DeferNodeStarts() { BehaviourSystem::exchangeDeferNodeStarts(previous); }
        } deferNodeStarts;

        if (!buildScene(
                pending,
                json,
                sourcePath,
                renderSystem,
                aspect,
                this,
                m_behaviourSystem,
                m_behaviourCreateContext))
        {
            // Drop pending tree while m_behaviourSystem still points at pending.behaviours so
            // Node dtors can removeForNode. Restore runs when restore goes out of scope.
            pending.root.reset();
            pending.behaviours.clear();
            releaseGpu(renderSystem, pending);
            return false;
        }
    }

    if (liveBehaviours)
    {
        liveBehaviours->clearWorld();
        liveBehaviours->takeFrom(pending.behaviours);
        // A new scene is not ready until its level script (or another behaviour) marks it.
        liveBehaviours->setWorldReady(false);
    }
    else
    {
        pending.behaviours.clear();
    }
    // Point at live before swapping m_root (old root Node dtor → removeForNode).
    m_behaviourSystem = liveBehaviours;

    destroyGpu(renderSystem);
    m_mainCamera = nullptr;
    m_events.clear();
    m_name = std::move(pending.name);
    m_kind = pending.kind;
    m_lighting = pending.lighting;
    m_physicsEnabled = pending.physicsEnabled;
    m_worldReady = false;
    m_levelScript = std::move(pending.levelScript);
    m_levelScriptFields = pending.levelScriptFields.is_object()
        ? std::move(pending.levelScriptFields)
        : nlohmann::json::object();
    m_scenePools = std::move(pending.scenePools);
    m_visualStyle = pending.visualStyle;
    m_indirectBounces = pending.indirectBounces;
    setVirtualGeometryMemory(pending.virtualMemoryMb);
    setVirtualGeometryMeshOcclusion(pending.virtualMeshOcclusion);
    m_gradeBlend = std::move(pending.gradeBlend);
    if (m_sharedPhysics)
    {
        if (m_root)
        {
            unbindColliders(*m_sharedPhysics, *m_root);
        }
    }
    else if (m_externalPhysicsStep)
    {
        if (m_physics && m_root)
        {
            unbindColliders(*m_physics, *m_root);
        }
    }
    else if (m_physics)
    {
        m_physics->reset();
    }
    m_root = std::move(pending.root);
    if (m_root)
    {
        m_root->setScene(this);
    }
    // The rubble of the scene that was there, its map of that scene's ground and the shapes
    // of that scene's meshes, and the lists of its destructibles' pieces, go with it. The
    // object stays, with what the game set on it: a reference to it kept by the game is good.
    if (m_rubbleSystem)
    {
        m_rubbleSystem->startOver();
        // Its floors went with it: the next scene's are given when it is drawn.
        m_rubbleFloorsSeen = 0;
    }
    // Whether its heap is ground is the scene's own, read from its file, and whether what
    // stands is a floor for it.
    setRubbleLayer(pending.rubbleLayer);
    setRubbleSolid(pending.rubbleSolid);
    setRubbleFloors(pending.rubbleFloors);
    m_pieceBatches.reset();
    m_meshAssets = std::move(pending.meshAssets);
    m_materials = std::move(pending.materials);
    m_textures = std::move(pending.textures);
    m_onDemand = std::move(pending.onDemand);
    m_untexturedMaterial = std::move(pending.untexturedMaterial);
    m_sourcePath = sourcePath;
    // What was read of the last scene's virtualized meshes is of its catalog and its
    // folder: the files it held open, their coarse forms, and the ids found to have none.
    // The pass let go of its meshes with its buffers (destroyGpu).
    m_virtualMeshes.reset();
    m_catalog = std::make_unique<SaveCatalog>();
    m_catalog->meshIds = std::move(pending.meshIds);
    m_catalog->materialIds = std::move(pending.materialIds);
    m_catalog->assets.reserve(pending.assets.size());
    for (auto& asset : pending.assets)
    {
        SaveCatalog::Asset record;
        record.id = std::move(asset.id);
        record.type = std::move(asset.type);
        record.file = std::move(asset.file);
        record.shader = std::move(asset.shader);
        record.name = std::move(asset.name);
        record.textures = std::move(asset.textures);
        record.resident = asset.resident;
        record.source = std::move(asset.source);
        m_catalog->assets.push_back(std::move(record));
    }
    invalidateInstantiateLookup();

    clearPools();

    if (m_root)
    {
        // The colliders that asked for the coarse form of their mesh, before their bodies
        // are made: none is ever made of the authored mesh.
        const std::function<void(Node&)> coarseColliders = [&](Node& node) {
            for (const auto& object : node.objects())
            {
                Collider* collider = object ? object->asCollider() : nullptr;
                if (collider && collider->shape() == ColliderShape::Mesh && collider->collisionMeshCoarse() &&
                    !collider->collisionMeshId().empty())
                {
                    const std::string meshId = collider->collisionMeshId();
                    collider->setCollisionMesh(meshId, colliderMesh(meshId, true));
                }
            }
            for (const auto& child : node.children())
            {
                if (child)
                {
                    coarseColliders(*child);
                }
            }
        };
        coarseColliders(*m_root);
    }
    if (PhysicsWorld* world = boundPhysics(); world && m_root)
    {
        bindColliders(*world, *m_root);
    }

    m_renderSystem = &renderSystem;
    // A document that instantiates keeps its own modal. Anything else puts this back.
    const bool pauseModal = m_uiCanvas && m_uiCanvas->modal;
    m_uiFile.clear();
    if (m_uiDocument)
    {
        m_uiDocument->clearRuntime();
        m_uiDocument->widgets.clear();
        m_uiDocument->atlases.clear();
    }
    if (m_uiCanvas)
    {
        // The canvas outlives the document: its tip keeps the face of the document just
        // cleared, and a scene with no UI file gives it no other. Hidden here, so a prefab
        // appended later (a pause menu) does not show its tips with a freed font.
        m_uiCanvas->tooltip().hideImmediate();
        m_uiCanvas->tooltip().setFont(nullptr);
        m_uiCanvas->modal = false;
        m_uiCanvas->panel().clear();
    }
    // clearWorld / clearRuntime can queue destroys of objects this load just
    // freed. Drop those pointers before the new scene allocates.
    m_destroyNodes.clear();
    m_destroyWidgets.clear();
    bool appliedUi = false;
    if (json.contains("uiFile") && json["uiFile"].is_string())
    {
        m_uiFile = json["uiFile"].get<std::string>();
        std::string uiError;
        if (ui::loadDocument(m_uiFile, *m_uiDocument, uiError))
        {
            appliedUi = ui::instantiate(*m_uiDocument, *m_uiCanvas, m_uiActions, renderSystem);
        }
        else if (!uiError.empty())
        {
            logError("Scene UI load: %s", uiError.c_str());
        }
    }
    if (m_uiCanvas && !appliedUi)
    {
        m_uiCanvas->modal = pauseModal;
    }

    if (m_root)
    {
        rebindLoadedTerrainLayers(*this, *m_root);
    }
    // The linked instances the file brought, built from their prefabs as they are now. Their
    // behaviours wait, like those of the nodes the file brought whole: all of them start in
    // startLoadedWorld below, when every node of the scene is there.
    if (m_root)
    {
        const bool deferred = BehaviourSystem::exchangeDeferNodeStarts(true);
        const int built = expandPrefabLinks(*m_root);
        BehaviourSystem::exchangeDeferNodeStarts(deferred);
        // Their colliders and characters have their bodies before any behaviour starts, like
        // those of the nodes the file brought whole: a ray cast from onStart finds a floor
        // that is a linked instance.
        if (PhysicsWorld* world = built > 0 ? boundPhysics() : nullptr)
        {
            bindColliders(*world, *m_root);
        }
    }
    // Prefab catalog is already readable. Instances stay inactive under Pool.
    // onStart and onWorldReady run after this, so the warm is not on the frame the player sees.
    applyScenePools();
    // A tile map's solid tiles are in its collider before anything moves.
    syncTilemapCollisionUnder(*this, root());
    // Every collider is already bound. markWorldReady from here is not cleared.
    if (liveBehaviours)
    {
        liveBehaviours->startLoadedWorld();
    }

    logInfo(
        "Loaded scene '%s' (%zu meshes, %zu materials)",
        m_name.c_str(),
        m_meshAssets.size(),
        m_materials.size());
    logInfo("Physics bodies: %d", boundPhysics() ? boundPhysics()->bodyCount() : 0);
    return true;
}

void Scene::destroyGpu(RenderSystem& renderSystem)
{
    // A swarm's buffers are the renderer's: back before it goes.
    ensureFrameLists();
    for (NodeObject* object : m_lists.effects)
    {
        if (Swarm* swarm = object ? object->asSwarm() : nullptr)
        {
            swarm->releaseGpu();
        }
        if (LiquidVolume* liquid = object ? object->asLiquidVolume() : nullptr)
        {
            liquid->releaseGpu();
        }
        if (LiquidSurface* water = object ? object->asLiquidSurface() : nullptr)
        {
            water->releaseGpu();
        }
    }
    // Every player, the inactive ones too: their textures are on materials. And every set of
    // mesh instances: its buffer is the renderer's, and the set would give it back when the
    // scene is destroyed, after the renderer is gone.
    if (m_root)
    {
        std::vector<Node*> stack{m_root.get()};
        while (!stack.empty())
        {
            Node* node = stack.back();
            stack.pop_back();
            for (const auto& object : node->objects())
            {
                if (VideoPlayer* player = object ? object->asVideoPlayer() : nullptr)
                {
                    player->releaseGpu();
                }
                if (CameraScreen* screen = object ? object->asCameraScreen() : nullptr)
                {
                    screen->releaseGpu();
                }
                if (MeshInstances* copies = object ? object->asMeshInstances() : nullptr)
                {
                    copies->releaseGpu();
                }
                if (Destructible* destructible = object ? object->asDestructible() : nullptr)
                {
                    destructible->releaseGpu();
                }
            }
            for (const auto& child : node->children())
            {
                if (child)
                {
                    stack.push_back(child.get());
                }
            }
        }
    }
    if (m_virtualPass)
    {
        m_virtualPass->releaseGpu();
    }
    if (m_pieceBatches)
    {
        m_pieceBatches->releaseGpu();
    }
    if (m_rubbleSystem)
    {
        m_rubbleSystem->releaseGpu();
    }
    releaseOwnedTextures(renderSystem, m_materials, m_textures);
    if (m_onDemand)
    {
        for (auto& entry : m_onDemand->pictures)
        {
            if (entry.second.texture)
            {
                renderSystem.forgetTexture(entry.second.texture.get());
                entry.second.texture.reset();
            }
        }
    }
    if (m_particleSprite)
    {
        renderSystem.forgetTexture(m_particleSprite.get());
        m_particleSprite.reset();
    }
    if (m_whiteTexture)
    {
        renderSystem.forgetTexture(m_whiteTexture.get());
        m_whiteTexture.reset();
    }
    m_fileTextures.clear();
    m_crispFileTextures.clear();
    // The renderer keeps the pointers of the last frame's tables and of its sky's picture.
    // It is told to let go of them when they can be this scene's. A scene that has given it
    // neither leaves them alone: one that is being read on the load thread is such a scene,
    // and the frame drawn meanwhile is another scene's, with that scene's grade and sky.
    const bool gaveGrade = !m_gradeTextures.empty();
    const bool gaveSky = m_skyCube != nullptr;
    m_gradeTextures.clear();
    if (gaveGrade)
    {
        renderSystem.setColorGrade(nullptr, 0.f);
        renderSystem.setColorGradeBlend(nullptr, 0.f, 0.f);
    }
    // forgetTexture lets the sky's picture go.
    reloadSkyImage(renderSystem);
    if (gaveSky)
    {
        renderSystem.setSkyImage(nullptr, SkyImageInfo{});
    }
    m_particleQuad.reset();

    // Atlas and font images are not in m_textures. Drop them while the device
    // allocator is still alive. Widgets keep their Atlas/Font pointers; only the
    // GPU images go, so a later behaviour teardown can still unlink the widgets.
    if (!m_uiDocument)
    {
        return;
    }
    for (auto& entry : m_uiDocument->runtimeAtlases)
    {
        if (!entry.second)
        {
            continue;
        }
        if (Texture* texture = entry.second->texture())
        {
            renderSystem.forgetTexture(texture);
        }
        entry.second->reset();
    }
    for (auto& entry : m_uiDocument->runtimeFonts)
    {
        if (!entry.second)
        {
            continue;
        }
        if (Texture* texture = entry.second->texture())
        {
            renderSystem.forgetTexture(texture);
        }
        entry.second->reset();
    }
}

void Scene::draw(RenderSystem& renderSystem)
{
    m_renderSystem = &renderSystem;
    m_givenView = false;
    if (Camera* active = Scene::camera())
    {
        const int fbWidth = renderSystem.framebufferWidth();
        const int fbHeight = renderSystem.framebufferHeight();
        active->setViewportPixels(fbWidth, fbHeight);
        if (m_screenAspect > 0.f)
        {
            // A screen's frame: drawn in the screen's shape over the whole picture, which is
            // then brought to the screen's size.
            active->setAspect(m_screenAspect);
        }
        else if (fbWidth > 0 && fbHeight > 0)
        {
            active->setAspect(static_cast<float>(fbWidth) / static_cast<float>(fbHeight));
        }
        renderSystem.setClearColor(active->background());
        renderSystem.setCullingMask(active->cullingMask());
        renderSystem.setVisualStyle(m_visualStyle);
        m_drawView = active->viewMatrix();
        m_drawCameraPos = active->worldPosition();
        const Matrix4 projection = active->projectionMatrix();
        renderSystem.setDrawToFarPlane(active->drawToFarPlane());
        renderSystem.setViewProjection(m_drawView, projection);
        renderSystem.setCameraPosition(m_drawCameraPos);
        submitFrame(renderSystem, &projection);
        return;
    }
    renderSystem.setDrawToFarPlane(false);
    renderSystem.setCullingMask(kLayerAll);
    renderSystem.setVisualStyle(m_visualStyle);
    submitFrame(renderSystem, nullptr);
}

void Scene::draw(
    RenderSystem& renderSystem,
    const Matrix4& view,
    const Matrix4& projection,
    const vector3& cameraPosition)
{
    m_renderSystem = &renderSystem;
    m_drawView = view;
    m_drawCameraPos = cameraPosition;
    m_givenView = true;
    m_givenViewProj = projection * view;
    m_givenEye = cameraPosition;
    renderSystem.setViewProjection(view, projection);
    renderSystem.setCameraPosition(cameraPosition);
    renderSystem.setCullingMask(kLayerAll);
    renderSystem.setVisualStyle(m_visualStyle);
    submitFrame(renderSystem, &projection);
}

void Scene::submitFrame(RenderSystem& renderSystem, const Matrix4* projection)
{
    // What the next update's animation is measured against (posedThisUpdate).
    m_poseViewValid = projection != nullptr;
    if (projection)
    {
        m_poseViewProj = (*projection) * m_drawView;
    }
    if (!m_root)
    {
        // An empty or unloaded scene still owns the frame: no lights, no occlusion, no draws.
        renderSystem.setAmbient(m_lighting.ambient);
        renderSystem.setSky(m_lighting.sky);
        renderSystem.setSoftToon(m_lighting.softToon);
        renderSystem.setWatercolor(m_lighting.watercolor);
        renderSystem.setPencil(m_lighting.pencil);
        renderSystem.setComic(m_lighting.comic);
        renderSystem.setToon(m_lighting.toon);
        renderSystem.setSceneIndirectBounces(m_indirectBounces);
        renderSystem.setFog(m_lighting.fog);
        renderSystem.setLightShafts(m_lighting.lightShafts);
        renderSystem.setColorGrade(nullptr, 0.f);
        renderSystem.setColorGradeBlend(nullptr, 0.f, 0.f);
        renderSystem.setSkyImage(nullptr, SkyImageInfo{});
        renderSystem.setLights(nullptr, 0);
        renderSystem.setBloomEnabled(false);
        renderSystem.setDepthOfField(false, DepthOfFieldSettings{});
        renderSystem.setVignette(0.f);
        renderSystem.noteScreenOcclusion(0, false, false);
        return;
    }
    std::vector<LightData>& lights = m_frameLights;
    lights.clear();
    m_frameLightKeys.clear();
    appendLights(lights, m_frameLightKeys);
    Frustum frustum;
    const Frustum* view = nullptr;
    if (projection)
    {
        frustum = extractFrustum((*projection) * m_drawView);
        view = &frustum;
    }
    LightData chosen[kMaxLights];
    int chosenCount = selectFrameLights(
        lights.data(),
        static_cast<int>(lights.size()),
        view,
        m_drawCameraPos,
        chosen,
        std::min(renderSystem.maxFrameLights(), kMaxLights),
        m_frameLightKeys.data(),
        &lightSelection());
    chosenCount = addSkyOccluder(
        m_lighting.sky,
        renderSystem.supportsSkyOcclusion(),
        chosen,
        chosenCount,
        std::min(renderSystem.maxFrameLights(), kMaxLights));

    renderSystem.setAmbient(m_lighting.ambient);

    renderSystem.setSky(m_lighting.sky);
    renderSystem.setSoftToon(m_lighting.softToon);
    renderSystem.setWatercolor(m_lighting.watercolor);
    renderSystem.setPencil(m_lighting.pencil);
    renderSystem.setComic(m_lighting.comic);
    renderSystem.setToon(m_lighting.toon);
    // The scene's own bounces, or 0 for the project's (set at start from project.json).
    renderSystem.setSceneIndirectBounces(m_indirectBounces);
    renderSystem.setFog(m_lighting.fog);
    renderSystem.setLightShafts(m_lighting.lightShafts);
    renderSystem.setColorGrade(gradeTexture(renderSystem), m_lighting.grade.strength);
    renderSystem.setColorGradeBlend(gradeBlendTexture(renderSystem), m_gradeBlend.amount, m_lighting.grade.strength);
    // Before setLights: the backends fill the sky block's picture slots there.
    applySkyImage(renderSystem);
    renderSystem.setLights(chosenCount > 0 ? chosen : nullptr, static_cast<std::uint32_t>(chosenCount));

    bool bloom = false;
    BloomSettings bloomSettings;
    if (m_postProcessEnabled)
    {
        if (Camera* active = camera())
        {
            bloom = active->postProcess().isPassEnabled("bloom");
            bloomSettings = active->bloomSettings();
        }
    }
    renderSystem.setBloomEnabled(bloom);
    renderSystem.setBloomSettings(bloomSettings);
    {
        // The camera's depth of field and vignette, while its post-processing is on.
        const Camera* lens = m_postProcessEnabled ? camera() : nullptr;
        const bool focus = lens && lens->postProcess().isPassEnabled("depthOfField");
        renderSystem.setDepthOfField(focus, focus ? lens->focusedDepthOfField(root()) : DepthOfFieldSettings{});
        renderSystem.setVignette(
            lens && lens->postProcess().isPassEnabled("vignette") ? lens->vignette().strength : 0.f);
    }

    int aoMode = 0;
    bool cavity = false;
    bool contact = false;
    if (m_postProcessEnabled)
    {
        if (Camera* active = camera())
        {
            const ScreenOcclusionRequest occlusion = screenOcclusionRequest(active->postProcess());
            aoMode = occlusion.aoMode;
            cavity = occlusion.cavity;
            contact = occlusion.contact;
        }
    }
    renderSystem.noteScreenOcclusion(aoMode, cavity, contact);

    submitRenderables(renderSystem);
    submitEffects(renderSystem);
}

bool Scene::save() const
{
    if (m_sourcePath.empty())
    {
        logError("Scene save: no source path (load a scene first)");
        return false;
    }
    return save(m_sourcePath);
}

bool Scene::save(const std::filesystem::path& path) const
{
    if (!m_root || !m_catalog)
    {
        logError("Scene save: scene is empty");
        return false;
    }

    nlohmann::json json = nlohmann::json::object();
    json["name"] = m_name;
    json["kind"] = sceneKindToString(m_kind);
    if (!m_uiFile.empty())
    {
        json["uiFile"] = m_uiFile;
    }
    json["visualStyle"] = visualStyleJsonId(m_visualStyle);
    json["physicsEnabled"] = m_physicsEnabled;
    if (m_virtualMemoryMb != kDefaultVirtualGeometryMemory)
    {
        json["virtualGeometryMemory"] = m_virtualMemoryMb;
    }
    if (m_virtualMeshOcclusion)
    {
        json["virtualGeometryMeshOcclusion"] = true;
    }
    if (rubbleSolid())
    {
        json["rubbleSolid"] = true;
        if (rubbleLayer() != kLayerDefault)
        {
            json["rubbleLayer"] = rubbleLayer();
        }
    }
    if (m_rubbleFloors)
    {
        json["rubbleFloors"] = true;
    }
    if (!m_levelScript.empty())
    {
        json["levelScript"] = m_levelScript;
        json["levelScriptFields"] = m_levelScriptFields.is_object() ? m_levelScriptFields : nlohmann::json::object();
    }
    const nlohmann::json pools = scenePoolsJson();
    if (!pools.empty())
    {
        json["pools"] = pools;
    }
    json["globalLighting"] = nlohmann::json::object();
    json["globalLighting"]["ambient"] = jsonVec3(m_lighting.ambient);
    writeSky(json["globalLighting"], m_lighting.sky, m_lighting.skyImage);
    writeSoftToon(json["globalLighting"], m_lighting.softToon);
    writeWatercolor(json["globalLighting"], m_lighting.watercolor);
    writePencil(json["globalLighting"], m_lighting.pencil);
    writeComic(json["globalLighting"], m_lighting.comic);
    writeToon(json["globalLighting"], m_lighting.toon);
    writeGrade(json["globalLighting"], m_lighting.grade, m_gradeBlend);
    writeFog(json["globalLighting"], m_lighting.fog);
    writeLightShafts(json["globalLighting"], m_lighting.lightShafts);
    // Only when the scene names its own: one that names none keeps the project's.
    if (m_indirectBounces >= 0)
    {
        json["globalLighting"]["disney"] = {{"indirectBounces", m_indirectBounces}};
    }

    nlohmann::json assets = nlohmann::json::array();
    for (const auto& asset : m_catalog->assets)
    {
        if (!asset.resident && asset.source.is_object())
        {
            assets.push_back(asset.source);
            continue;
        }
        nlohmann::json assetJson = nlohmann::json::object();
        assetJson["id"] = asset.id;
        assetJson["type"] = asset.type;
        if (asset.type == "mesh")
        {
            assetJson["file"] = asset.file;
        }
        else if (asset.type == "material")
        {
            if (!asset.name.empty() && asset.name != asset.id)
            {
                assetJson["name"] = asset.name;
            }
            const Material* live = nullptr;
            for (const auto& [material, id] : m_catalog->materialIds)
            {
                if (id != asset.id || !material)
                {
                    continue;
                }
                live = material;
                break;
            }
            // The catalog shader is the value from load. Inspector edits change the
            // live material and must be the saved one.
            const std::string& shader = (live && !live->shader().empty()) ? live->shader() : asset.shader;
            if (!shader.empty())
            {
                assetJson["shader"] = shader;
            }
            if (live)
            {
                assetJson["metallic"] = jsonNumber(live->metallic());
                assetJson["roughness"] = jsonNumber(live->roughness());
                assetJson["albedoColor"] = jsonVec3(live->albedoColor());
                assetJson["emissive"] = jsonVec3(live->emissiveColor());
                assetJson["emissiveIntensity"] = jsonNumber(live->emissiveIntensity());
                if (live->transparent())
                {
                    assetJson["transparent"] = true;
                    if (std::fabs(live->opacity() - 1.f) > 1.0e-4f)
                    {
                        assetJson["opacity"] = jsonNumber(live->opacity());
                    }
                }
                if (live->cutout())
                {
                    assetJson["cutout"] = true;
                    if (std::fabs(live->alphaCutoff() - 0.5f) > 1.0e-4f)
                    {
                        assetJson["alphaCutoff"] = jsonNumber(live->alphaCutoff());
                    }
                }
                if (live->doubleSided())
                {
                    assetJson["doubleSided"] = true;
                }
                if (live->faceShade() > 0.f)
                {
                    assetJson["faceShade"] = jsonNumber(live->faceShade());
                }
                if (live->faceFlat() > 0.f)
                {
                    assetJson["faceFlat"] = jsonNumber(live->faceFlat());
                }
                // Only when it is not the scene's line, so a material without one saves as it was.
                if (std::fabs(live->lineWidth() - 1.f) > 1e-6f)
                {
                    assetJson["lineWidth"] = jsonNumber(live->lineWidth());
                }
            }
            if (!asset.textures.empty())
            {
                nlohmann::json textures = nlohmann::json::object();
                for (const auto& slot : asset.textures)
                {
                    textures[slot.first] = slot.second;
                }
                assetJson["textures"] = std::move(textures);
            }
        }
        assets.push_back(std::move(assetJson));
    }
    json["assets"] = std::move(assets);

    nlohmann::json nodes = nlohmann::json::array();
    for (const auto& child : m_root->children())
    {
        if (!child || isRuntimeNode(child.get()))
        {
            continue;
        }
        nlohmann::json nodeJson =
            writeNode(*child, m_catalog->meshIds, m_catalog->materialIds, m_untexturedMaterial.get(), m_behaviourSystem);
        if (nodeJson.is_null() || nodeJson.empty())
        {
            logError("Scene save failed while writing nodes");
            return false;
        }
        collapsePrefabLinks(nodeJson, false);
        nodes.push_back(std::move(nodeJson));
    }
    json["nodes"] = std::move(nodes);

    const auto resolved = path.is_absolute() ? path : resolveResourcePath(path);
    std::error_code ec;
    std::filesystem::create_directories(resolved.parent_path(), ec);

    std::ofstream file(resolved);
    if (!file)
    {
        logError("Failed to write scene: %s", resolved.string().c_str());
        return false;
    }
    file << json.dump(2) << '\n';
    if (!file)
    {
        logError("Failed to write scene: %s", resolved.string().c_str());
        return false;
    }

    logInfo("Saved scene '%s' to %s", m_name.c_str(), resolved.string().c_str());
    return true;
}

} // namespace mh
