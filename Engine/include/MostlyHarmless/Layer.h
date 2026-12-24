#pragma once

#include "MostlyHarmless/Api.h"

#include <cstdint>
#include <filesystem>
#include <string>

namespace mh
{

// Builtin layers. kLayerCount stays 5 so a project with no physics block keeps the builtin matrix.
constexpr int kBuiltinLayerCount = 5;
constexpr int kLayerCount = kBuiltinLayerCount;
constexpr int kMaxCollisionLayers = 32;
constexpr const char* kLayerNames[kLayerCount] = {
    "Default",
    "Environment",
    "Characters",
    "UI",
    "Hidden"};

constexpr std::uint32_t kLayerDefault = 1u << 0;
constexpr std::uint32_t kLayerEnvironment = 1u << 1;
constexpr std::uint32_t kLayerCharacters = 1u << 2;
constexpr std::uint32_t kLayerUI = 1u << 3;
constexpr std::uint32_t kLayerHidden = 1u << 4;
constexpr std::uint32_t kLayerAll = 0xFFFFFFFFu;

// count is the high-water mark. A custom slot with used == false is an empty hole.
// The hole keeps its index so a saved scene bit does not start meaning another layer.
struct CollisionLayerTable
{
    int count = kBuiltinLayerCount;
    std::string name[kMaxCollisionLayers];
    bool used[kMaxCollisionLayers]{};
    bool collide[kMaxCollisionLayers][kMaxCollisionLayers]{};
};

struct ProjectPhysics
{
    bool present = false;
    CollisionLayerTable layers;
    // "maxBodies": how many bodies the project's worlds are made for
    // (PhysicsWorld::setCapacity). 4096 when the key is not there.
    int maxBodies = 4096;
};

MH_API CollisionLayerTable defaultCollisionLayers();
MH_API CollisionLayerTable sanitizeCollisionLayers(CollisionLayerTable table);
MH_API bool collisionLayersEqual(const CollisionLayerTable& a, const CollisionLayerTable& b);
// Empty when the table can be saved. Otherwise a sentence for the Physics tab.
MH_API std::string collisionLayersRejectReason(const CollisionLayerTable& table);
MH_API bool collisionLayersAdd(CollisionLayerTable& table, const std::string& name, std::string& error);
MH_API void collisionLayersRemove(CollisionLayerTable& table, int index);
MH_API void collisionLayersSetPair(CollisionLayerTable& table, int a, int b, bool on);

MH_API const CollisionLayerTable& collisionLayers();
MH_API void setCollisionLayers(CollisionLayerTable table);
MH_API bool collisionLayersCollide(int a, int b);
MH_API bool collisionLayerCollidesWithAny(int layer);
// -1 when the name is not a live layer. Compare ignores case.
MH_API int findCollisionLayer(const std::string& name);
MH_API const char* collisionLayerName(int index);

// project.json "physics". present is false when the key is absent, and layers is the builtin matrix.
MH_API ProjectPhysics loadProjectPhysics(const std::filesystem::path& projectJsonPath);
// The physics object, ready to store under the "physics" key.
MH_API std::string collisionLayersToPhysicsJson(const CollisionLayerTable& table);
// Reads project.json beside the content directory. A missing key installs the builtin matrix.
// The worlds made from then on are made for the project's "maxBodies".
MH_API void reloadCollisionLayersFromProject(const std::filesystem::path& projectJsonPath);

inline const char* layerName(int index)
{
    return collisionLayerName(index);
}

} // namespace mh
