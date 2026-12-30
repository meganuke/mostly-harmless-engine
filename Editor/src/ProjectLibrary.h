#pragma once

#include "MostlyHarmless/Config.h"
#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/VisualStyle.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

// One node of a skinned model stored on a single library asset.
struct LibraryPart
{
    std::string name;
    int parent = -1;
    std::string meshId;
    std::string meshFile;
    std::string materialId;
    std::string sourceNode;
    int sourceMaterial = -1;
    float position[3]{0.f, 0.f, 0.f};
    float rotation[4]{0.f, 0.f, 0.f, 1.f};
    float scale[3]{1.f, 1.f, 1.f};
};

struct LibraryAsset
{
    std::string id;
    std::string type;
    std::string file;
    std::string shader;
    std::string name;
    // Project-relative original (Source/...). Empty on cooked-only assets.
    std::string source;
    // "blender" applies the Z-up correction. "yup" leaves FBX and other files as authored.
    std::string axis;
    // Texture assets: "srgb" or "linear".
    std::string colorSpace;
    bool directXNormal = false;
    // Mesh assets: library id of the material cooked with the mesh.
    std::string materialId;
    // True when materialId is a library material this mesh does not own.
    // Reimport recooks the mesh and must not write maps onto that material.
    bool sharedMaterial = false;
    // Mesh assets: uniform scale baked into cooked positions. 1 leaves the file size unchanged.
    float importScale = 1.f;
    // Mesh assets: a virtualized form is cooked beside the mesh (<file>.mhvmesh, VirtualMesh.h)
    // and cooked again with it.
    bool virtualGeometry = false;
    // Mesh assets: false cooks the mesh without the vertex colours of its source file
    // (ModelImportRequest::vertexColors), on the import and on every reimport.
    bool vertexColors = true;
    // Hierarchy piece: Assimp path under the file root. "." is the file root.
    // Empty cooks the file flattened.
    std::string sourceNode;
    // Assimp material index for a hierarchy piece. -1 cooks every triangle on sourceNode.
    int sourceMaterial = -1;
    // Skinned model: one library entry. Placing the asset builds these nodes.
    std::vector<LibraryPart> parts;
    std::map<std::string, std::string> textures;
    // Material slots: original file and the color space recorded at import.
    std::map<std::string, std::string> textureSources;
    std::map<std::string, std::string> textureColorSpaces;
    std::map<std::string, bool> textureDirectX;
    float metallic = 0.f;
    float roughness = 0.5f;
    float albedoColor[3]{1.f, 1.f, 1.f};
    float emissiveColor[3]{0.f, 0.f, 0.f};
    float emissiveIntensity = 0.f;
    // Standard materials. Off keeps the solid shader. Opacity is the color alpha.
    bool transparent = false;
    float opacity = 1.f;
    bool cutout = false;
    float alphaCutoff = 0.5f;
    bool doubleSided = false;
    // The face shade of a Toon material (mh::Material::faceShade), 0 to 1.
    float faceShade = 0.f;
    float faceFlat = 0.f;
    // The Soft toon ink line as a share of the scene's (mh::Material::lineWidth), 0 to 4.
    float lineWidth = 1.f;
    // Mesh with several submesh materials, in submesh order. Empty for one material.
    std::vector<std::string> materialIds;
};

// File > Build Game. Windows title stays in graphics.window.title.
// present is false until project.json has a "build" object.
struct ProjectBuildSettings
{
    bool present = false;
    std::string windowsIcon;
    std::string windowsVersion;
    std::string webTitle;
    std::string webIcon;
    std::string webVersion;
    // build.packPerScene: an optimized package gets a pack per scene beside the shared one.
    bool packPerScene = false;
};

// What one platform has of its own in the project's graphics (project.json
// "graphics.platforms.<name>"): keys of the graphics block, with the values that platform
// goes by in place of the project's. A key that is not there leaves the project's value.
struct ProjectPlatformGraphics
{
    // The JSON text of that object, as checkPlatformGraphics takes it. Empty: nothing.
    std::string own;
    // What project.json has there that the editor does not take (a key it does not know, a
    // value of the wrong kind), as the JSON text of an object. The editor does not go by
    // it, and writes it back as it was. Empty: nothing.
    std::string unread;

    // Nothing of its own that the editor takes.
    bool empty() const;
};

// What a platform has of its own, with `given` (the JSON text of an object) put over it as
// the engine puts a platform's values over the project's: a value takes the place of the
// one there, null takes it out, and `window` and `lod` are gone over key by key. Returns
// the JSON text of the object that is left, "{}" for nothing.
std::string mergedPlatformGraphics(const std::string& own, const std::string& given);

// The names "graphics.platforms" takes: one for each kind of package.
bool isGraphicsPlatform(const std::string& name);
// Whether `own`, the JSON text of an object, is what that platform may have of its own, and
// what is wrong with it when it is not. A platform has a renderer (not the web, which draws
// with WebGPU), a window's width, height and fullscreen (the title is the game's),
// indirectBounces, antiAliasing, renderScale, shadowQuality, lod, textureCompression,
// maxTextureSize and compressedUiSheets, each as the graphics block has it.
bool checkPlatformGraphics(const std::string& platform, const std::string& own, std::string& error);
// 0, or a size in pixels a package's textures can be held to.
bool validMaxTextureSize(int size);

// Project-owned Game/Build window + renderer settings (project.json "graphics").
struct ProjectGraphics
{
    bool present = false;
    std::string renderer = "opengl";
    int width = 1280;
    int height = 720;
    std::string title = "Mostly Harmless";
    // The game starts filling the screen. Whoever plays a built game changes it in engine.json.
    bool fullscreen = false;
    // Disney indirect gathers. Missing key stays at 2.
    int indirectBounces = 2;
    // "none" or "bc7". Missing key is none. With bc7, Build Game and Play write a BC7 copy
    // next to every material texture and the game loads it.
    std::string textureCompression = "none";
    // Missing key is false. With true the game loads the compressed copy of a UI atlas's
    // image when one made from it lies beside it.
    bool compressedUiSheets = false;
    // "bc7" or "bc5". Missing key is bc7. With bc5, and textureCompression bc7, the copy of
    // a normal map is made of BC5 blocks: its x and y alone, each with its own values.
    std::string normalMapCompression = "bc7";
    // "smaa", "taa" or "off". Missing key is smaa. taa is temporal anti-aliasing; off is
    // none at all.
    std::string antiAliasing = "smaa";
    // 0.5 to 1. Missing key is 1. The share of the picture's size the scene is drawn at.
    // Only taa uses it.
    float renderScale = 1.f;
    // "low", "medium" or "high". Missing key is high. The size of the shadow atlas and the
    // number of cascades, on every renderer (Render/ShadowAtlas.h, ShadowAtlasLayout).
    std::string shadowQuality = "high";
    // "lod": the level-of-detail settings (Lod.h). Missing keys keep the engine's defaults:
    // bias 1 and the animation's off.
    mh::LodSettings lod;
    // 0 (no limit, and the missing key) or the longest side in pixels of a material texture
    // in a package: a larger one is halved in the package until it fits. The project keeps
    // its textures as they are.
    int maxTextureSize = 0;
    // "platforms": what each platform has of its own, by its name ("windows", "mac", "linux",
    // "web"). One with nothing of its own is not kept.
    std::map<std::string, ProjectPlatformGraphics> platforms;
    // What "platforms" has under a name that is no platform, or that is no object, as the
    // JSON text of an object: written back as it was. Empty: nothing.
    std::string otherPlatforms;

    // The graphics a game on that platform goes by: the project's, with what the platform
    // has of its own over them, as the engine reads the block (mh::platformGraphicsJson).
    ProjectGraphics forPlatform(const std::string& platform) const;
};

class ProjectLibrary
{
public:
    bool load(const std::filesystem::path& path);
    bool save() const;

    const std::filesystem::path& path() const { return m_path; }
    const std::vector<LibraryAsset>& assets() const { return m_assets; }

    // The visual style is not here: each scene has its own (Scene::visualStyle). An
    // older project.json's "visualStyle" key is not read, and goes on the next save.

    const ProjectGraphics& graphics() const { return m_graphics; }
    bool setGraphics(ProjectGraphics graphics);
    // Same fields as setGraphics. Does not write project.json.
    void assignGraphics(ProjectGraphics graphics);

    const ProjectBuildSettings& buildSettings() const { return m_build; }
    // Does not write project.json. present becomes true.
    void setBuildSettings(ProjectBuildSettings settings);

    // Splash screen shown by the game before the startup scene. present is false
    // until project.json has a "splash" object (or setSplash is called).
    const mh::ProjectSplash& splash() const { return m_splash; }
    bool setSplash(mh::ProjectSplash splash);

    // Collision layers and the pair matrix. present is false until project.json
    // has a "physics" object (or setPhysics is called).
    bool physicsPresent() const { return m_physicsPresent; }
    const mh::CollisionLayerTable& physics() const { return m_physics; }
    bool setPhysics(mh::CollisionLayerTable table);

    // Packaged player stem, without .exe. present is false until project.json has
    // an "executable" string (or setExecutable is called). setExecutable does not save.
    bool executablePresent() const { return m_executablePresent; }
    const std::string& executable() const { return m_executable; }
    void setExecutable(std::string stem);
    // Drops the key. The package then uses game.exe. Does not write project.json.
    void clearExecutable();

    // Included scene paths and the one Game loads first. present is false until
    // project.json has a "scenes" array (or setScenes is called).
    bool scenesPresent() const { return m_scenesPresent; }
    const std::vector<std::string>& scenes() const { return m_scenes; }
    const std::string& startupScene() const { return m_startupScene; }
    bool setScenes(std::vector<std::string> included, std::string startup);

    // Session behaviours Game starts with no node. present is false until
    // project.json has a "sessionScripts" array (or setSessionScripts is called).
    bool sessionScriptsPresent() const { return m_sessionScriptsPresent; }
    const std::vector<std::string>& sessionScripts() const { return m_sessionScripts; }
    bool setSessionScripts(std::vector<std::string> scripts);

    // project.json "localization": {"defaultLanguage"}: the language a key falls back to
    // (Localization.h). Empty drops the block. A code that is not isLanguageCode is refused.
    const std::string& defaultLanguage() const { return m_defaultLanguage; }
    bool setDefaultLanguage(std::string code);

    static std::string sanitizeId(std::string stem);
    std::string uniqueId(std::string stem) const;
    bool add(LibraryAsset asset);
    bool remove(const std::string& id);
    bool rename(const std::string& oldId, const std::string& newId);
    LibraryAsset* find(const std::string& id);
    const LibraryAsset* find(const std::string& id) const;
    LibraryAsset* findOfType(const std::string& id, const std::string& type);

private:
    std::filesystem::path m_path;
    std::vector<LibraryAsset> m_assets;
    ProjectGraphics m_graphics;
    ProjectBuildSettings m_build;
    mh::ProjectSplash m_splash;
    bool m_physicsPresent = false;
    // "maxBodies" of the project's physics object, kept through a save of the layers.
    int m_physicsMaxBodies = 4096;
    mh::CollisionLayerTable m_physics = mh::defaultCollisionLayers();
    bool m_executablePresent = false;
    std::string m_executable;
    bool m_scenesPresent = false;
    std::vector<std::string> m_scenes;
    std::string m_startupScene;
    std::string m_defaultLanguage;
    bool m_sessionScriptsPresent = false;
    std::vector<std::string> m_sessionScripts;
};
