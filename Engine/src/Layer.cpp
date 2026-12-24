#include "MostlyHarmless/Layer.h"
#include "FilesJson.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/PhysicsWorld.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <fstream>

namespace mh
{
namespace
{

CollisionLayerTable g_layers = defaultCollisionLayers();

std::string foldLayer(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

std::string trimLayer(std::string text)
{
    while (!text.empty() && (text.back() == ' ' || text.back() == '\t' || text.back() == '\r'))
    {
        text.pop_back();
    }
    std::size_t start = 0;
    while (start < text.size() && (text[start] == ' ' || text[start] == '\t'))
    {
        ++start;
    }
    if (start > 0)
    {
        text.erase(0, start);
    }
    return text;
}

bool normalizedLayerName(std::string text, std::string& out)
{
    text = trimLayer(std::move(text));
    if (text.empty() || text.size() > 24)
    {
        return false;
    }
    for (unsigned char c : text)
    {
        if (std::isalnum(c) || c == ' ' || c == '_' || c == '-')
        {
            continue;
        }
        return false;
    }
    out = std::move(text);
    return true;
}

void clearPair(CollisionLayerTable& table, int index)
{
    for (int other = 0; other < kMaxCollisionLayers; ++other)
    {
        table.collide[index][other] = false;
        table.collide[other][index] = false;
    }
}

bool nameTaken(const CollisionLayerTable& table, const std::string& folded, int skip)
{
    for (int i = 0; i < table.count; ++i)
    {
        if (i == skip || !table.used[i])
        {
            continue;
        }
        if (foldLayer(table.name[i]) == folded)
        {
            return true;
        }
    }
    for (int i = 0; i < kBuiltinLayerCount; ++i)
    {
        if (i == skip)
        {
            continue;
        }
        if (foldLayer(kLayerNames[i]) == folded)
        {
            return true;
        }
    }
    return false;
}

bool matrixOn(const nlohmann::json& cell)
{
    if (cell.is_boolean())
    {
        return cell.get<bool>();
    }
    if (cell.is_number())
    {
        return cell.get<int>() != 0;
    }
    return false;
}

} // namespace

CollisionLayerTable defaultCollisionLayers()
{
    CollisionLayerTable table;
    table.count = kBuiltinLayerCount;
    for (int i = 0; i < kBuiltinLayerCount; ++i)
    {
        table.name[i] = kLayerNames[i];
        table.used[i] = true;
    }
    for (int a = 0; a < 3; ++a)
    {
        for (int b = 0; b < 3; ++b)
        {
            table.collide[a][b] = true;
        }
    }
    return table;
}

CollisionLayerTable sanitizeCollisionLayers(CollisionLayerTable table)
{
    if (table.count < kBuiltinLayerCount)
    {
        table.count = kBuiltinLayerCount;
    }
    if (table.count > kMaxCollisionLayers)
    {
        table.count = kMaxCollisionLayers;
    }
    for (int i = 0; i < kBuiltinLayerCount; ++i)
    {
        table.name[i] = kLayerNames[i];
        table.used[i] = true;
    }
    for (int i = kBuiltinLayerCount; i < table.count; ++i)
    {
        std::string name;
        if (!table.used[i] || !normalizedLayerName(table.name[i], name) || nameTaken(table, foldLayer(name), i))
        {
            table.used[i] = false;
            table.name[i].clear();
            clearPair(table, i);
            continue;
        }
        table.name[i] = std::move(name);
        table.used[i] = true;
    }
    for (int i = table.count; i < kMaxCollisionLayers; ++i)
    {
        table.used[i] = false;
        table.name[i].clear();
        clearPair(table, i);
    }
    for (int a = 0; a < table.count; ++a)
    {
        for (int b = a; b < table.count; ++b)
        {
            const bool on = table.used[a] && table.used[b] && (table.collide[a][b] || table.collide[b][a]);
            table.collide[a][b] = on;
            table.collide[b][a] = on;
        }
    }
    while (table.count > kBuiltinLayerCount && !table.used[table.count - 1])
    {
        --table.count;
    }
    return table;
}

bool collisionLayersEqual(const CollisionLayerTable& a, const CollisionLayerTable& b)
{
    if (a.count != b.count)
    {
        return false;
    }
    for (int i = 0; i < a.count; ++i)
    {
        if (a.used[i] != b.used[i] || a.name[i] != b.name[i])
        {
            return false;
        }
        for (int j = 0; j < a.count; ++j)
        {
            if (a.collide[i][j] != b.collide[i][j])
            {
                return false;
            }
        }
    }
    return true;
}

std::string collisionLayersRejectReason(const CollisionLayerTable& table)
{
    if (table.count < kBuiltinLayerCount || table.count > kMaxCollisionLayers)
    {
        return "The layer list is outside 5 to 32.";
    }
    for (int i = kBuiltinLayerCount; i < table.count; ++i)
    {
        if (!table.used[i])
        {
            continue;
        }
        std::string name;
        if (!normalizedLayerName(table.name[i], name))
        {
            return "Use 1 to 24 letters, digits, spaces, _ or -.";
        }
        if (nameTaken(table, foldLayer(name), i))
        {
            return "That name is already a layer.";
        }
    }
    return {};
}

bool collisionLayersAdd(CollisionLayerTable& table, const std::string& name, std::string& error)
{
    std::string clean;
    if (!normalizedLayerName(name, clean))
    {
        error = "Use 1 to 24 letters, digits, spaces, _ or -.";
        return false;
    }
    if (nameTaken(table, foldLayer(clean), -1))
    {
        error = "That name is already a layer.";
        return false;
    }
    if (table.count >= kMaxCollisionLayers)
    {
        error = "The project already has 32 layers.";
        return false;
    }
    const int index = table.count;
    table.name[index] = std::move(clean);
    table.used[index] = true;
    clearPair(table, index);
    for (int solid = 0; solid < 3; ++solid)
    {
        table.collide[index][solid] = true;
        table.collide[solid][index] = true;
    }
    table.collide[index][index] = true;
    table.count = index + 1;
    error.clear();
    return true;
}

void collisionLayersRemove(CollisionLayerTable& table, int index)
{
    if (index < kBuiltinLayerCount || index >= table.count || !table.used[index])
    {
        return;
    }
    table.used[index] = false;
    table.name[index].clear();
    clearPair(table, index);
    while (table.count > kBuiltinLayerCount && !table.used[table.count - 1])
    {
        --table.count;
    }
}

void collisionLayersSetPair(CollisionLayerTable& table, int a, int b, bool on)
{
    if (a < 0 || b < 0 || a >= table.count || b >= table.count)
    {
        return;
    }
    if (!table.used[a] || !table.used[b])
    {
        return;
    }
    table.collide[a][b] = on;
    table.collide[b][a] = on;
}

const CollisionLayerTable& collisionLayers()
{
    return g_layers;
}

void setCollisionLayers(CollisionLayerTable table)
{
    g_layers = sanitizeCollisionLayers(std::move(table));
}

bool collisionLayersCollide(int a, int b)
{
    if (a < 0 || b < 0 || a >= g_layers.count || b >= g_layers.count)
    {
        return false;
    }
    if (!g_layers.used[a] || !g_layers.used[b])
    {
        return false;
    }
    return g_layers.collide[a][b];
}

bool collisionLayerCollidesWithAny(int layer)
{
    if (layer < 0 || layer >= g_layers.count || !g_layers.used[layer])
    {
        return false;
    }
    for (int other = 0; other < g_layers.count; ++other)
    {
        if (g_layers.used[other] && g_layers.collide[layer][other])
        {
            return true;
        }
    }
    return false;
}

int findCollisionLayer(const std::string& name)
{
    const std::string folded = foldLayer(trimLayer(name));
    if (folded.empty())
    {
        return -1;
    }
    for (int i = 0; i < g_layers.count; ++i)
    {
        if (g_layers.used[i] && foldLayer(g_layers.name[i]) == folded)
        {
            return i;
        }
    }
    return -1;
}

const char* collisionLayerName(int index)
{
    if (index < 0 || index >= g_layers.count || !g_layers.used[index] || g_layers.name[index].empty())
    {
        return "Layer";
    }
    return g_layers.name[index].c_str();
}

ProjectPhysics loadProjectPhysics(const std::filesystem::path& projectJsonPath)
{
    ProjectPhysics out;
    out.layers = defaultCollisionLayers();
    mh::JsonFile file(projectJsonPath);
    if (!file)
    {
        return out;
    }
    try
    {
        nlohmann::json json;
        file >> json;
        if (!json.contains("physics") || !json["physics"].is_object())
        {
            return out;
        }
        out.present = true;
        const nlohmann::json& physics = json["physics"];
        if (physics.contains("maxBodies") && physics["maxBodies"].is_number())
        {
            out.maxBodies = std::clamp(static_cast<int>(physics["maxBodies"].get<double>()), 1024, 65536);
        }
        CollisionLayerTable table = defaultCollisionLayers();
        bool sawMatrix = false;
        if (physics.contains("layers") && physics["layers"].is_array())
        {
            const nlohmann::json& layers = physics["layers"];
            const int n = std::min(kMaxCollisionLayers, static_cast<int>(layers.size()));
            table.count = std::max(kBuiltinLayerCount, n);
            for (int i = kBuiltinLayerCount; i < n; ++i)
            {
                table.used[i] = false;
                table.name[i].clear();
                if (layers[i].is_string())
                {
                    table.name[i] = layers[i].get<std::string>();
                    table.used[i] = !trimLayer(table.name[i]).empty();
                }
            }
        }
        if (physics.contains("matrix") && physics["matrix"].is_array())
        {
            sawMatrix = true;
            for (int a = 0; a < kMaxCollisionLayers; ++a)
            {
                for (int b = 0; b < kMaxCollisionLayers; ++b)
                {
                    table.collide[a][b] = false;
                }
            }
            const nlohmann::json& matrix = physics["matrix"];
            const int rows = std::min(table.count, static_cast<int>(matrix.size()));
            for (int a = 0; a < rows; ++a)
            {
                if (!matrix[a].is_array())
                {
                    continue;
                }
                const int cols = std::min(table.count, static_cast<int>(matrix[a].size()));
                for (int b = 0; b < cols; ++b)
                {
                    table.collide[a][b] = matrixOn(matrix[a][b]);
                }
            }
        }
        if (!sawMatrix)
        {
            for (int i = kBuiltinLayerCount; i < table.count; ++i)
            {
                if (!table.used[i])
                {
                    continue;
                }
                for (int solid = 0; solid < 3; ++solid)
                {
                    table.collide[i][solid] = true;
                    table.collide[solid][i] = true;
                }
                table.collide[i][i] = true;
            }
        }
        out.layers = sanitizeCollisionLayers(std::move(table));
    }
    catch (const std::exception& ex)
    {
        logError(
            "Failed to parse physics layers in %s: %s",
            pathToUtf8(projectJsonPath).c_str(),
            ex.what());
        out = ProjectPhysics{};
        out.layers = defaultCollisionLayers();
    }
    return out;
}

std::string collisionLayersToPhysicsJson(const CollisionLayerTable& table)
{
    const CollisionLayerTable clean = sanitizeCollisionLayers(table);
    nlohmann::json physics = nlohmann::json::object();
    physics["layers"] = nlohmann::json::array();
    physics["matrix"] = nlohmann::json::array();
    for (int i = 0; i < clean.count; ++i)
    {
        physics["layers"].push_back(clean.used[i] ? clean.name[i] : "");
        nlohmann::json row = nlohmann::json::array();
        for (int j = 0; j < clean.count; ++j)
        {
            row.push_back(clean.collide[i][j] ? 1 : 0);
        }
        physics["matrix"].push_back(std::move(row));
    }
    return physics.dump();
}

void reloadCollisionLayersFromProject(const std::filesystem::path& projectJsonPath)
{
    const ProjectPhysics physics = loadProjectPhysics(projectJsonPath);
    setCollisionLayers(physics.layers);
    PhysicsWorld::setCapacity(physics.maxBodies);
}

} // namespace mh
