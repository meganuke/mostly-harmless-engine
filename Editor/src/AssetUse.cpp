#include "AssetUse.h"

#include "ProjectLibrary.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>

namespace
{

// What is looked for: a material by its id, or a mesh by any of the ids it goes by.
struct Wanted
{
    bool mesh = false;
    const std::vector<std::string>* ids = nullptr;
};

bool isText(const nlohmann::json& value, const Wanted& wanted)
{
    if (!value.is_string())
    {
        return false;
    }
    const std::string& text = value.get_ref<const std::string&>();
    return std::find(wanted.ids->begin(), wanted.ids->end(), text) != wanted.ids->end();
}

bool listHolds(const nlohmann::json& list, const Wanted& wanted)
{
    if (!list.is_array())
    {
        return false;
    }
    for (const auto& entry : list)
    {
        if (isText(entry, wanted))
        {
            return true;
        }
    }
    return false;
}

// The keys a component writes the id under: a material's, or a mesh's.
bool isNamingKey(const std::string& key, const Wanted& wanted)
{
    return wanted.mesh ? key == "mesh" : key == "material" || key == "insideMaterial";
}

// The key of a list of ids: a mesh's slots, or a swarm's other models, each of which is a
// mesh's id or a component of its own with a mesh and a material.
bool isListKey(const std::string& key, const Wanted& wanted)
{
    return wanted.mesh ? key == "variants" : key == "materials";
}

// {"type": "mesh", "id": ...}: the object that draws a mesh names it by "id".
bool isMeshObject(const nlohmann::json& object)
{
    if (!object.is_object() || !object.contains("type") || !object["type"].is_string())
    {
        return false;
    }
    std::string type = object["type"].get<std::string>();
    std::transform(type.begin(), type.end(), type.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return type == "mesh";
}

bool changesName(const nlohmann::json& changes, const Wanted& wanted);

// A component, or anything inside one: a swarm's other models are objects in a list. Or a
// node with what is under it, when a linked instance added one.
bool valueNames(const nlohmann::json& value, const Wanted& wanted)
{
    if (value.is_object())
    {
        if (wanted.mesh && isMeshObject(value) && value.contains("id") && isText(value["id"], wanted))
        {
            return true;
        }
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            const nlohmann::json& held = it.value();
            if (isNamingKey(it.key(), wanted) && isText(held, wanted))
            {
                return true;
            }
            if (isListKey(it.key(), wanted) && listHolds(held, wanted))
            {
                return true;
            }
            // A behaviour's fields are the game's own words, not a component's.
            if (it.key() == "behaviours")
            {
                continue;
            }
            // A linked instance in here: what it changed, each with a path and a value.
            if (it.key() == "overrides" && held.is_array())
            {
                if (changesName(held, wanted))
                {
                    return true;
                }
                continue;
            }
            if (held.is_structured() && valueNames(held, wanted))
            {
                return true;
            }
        }
    }
    else if (value.is_array())
    {
        for (const auto& entry : value)
        {
            if (entry.is_structured() && valueNames(entry, wanted))
            {
                return true;
            }
        }
    }
    return false;
}

bool isIndex(const std::string& name)
{
    return name == "-" || (!name.empty() && name.find_first_not_of("0123456789") == std::string::npos);
}

// The names of a JSON pointer: "/objects/0/material" is objects, 0, material.
std::vector<std::string> pointerNames(const std::string& path)
{
    std::vector<std::string> names;
    std::size_t at = 0;
    while (at < path.size())
    {
        if (path[at] == '/')
        {
            ++at;
        }
        const std::size_t end = std::min(path.find('/', at), path.size());
        names.push_back(path.substr(at, end - at));
        at = end;
    }
    return names;
}

// One change of a linked instance: {"path": a JSON pointer into the prefab's node, "value"}.
// A change that takes something out has no value.
bool overrideNames(const nlohmann::json& op, const Wanted& wanted)
{
    if (!op.is_object() || !op.contains("value") || !op.contains("path") || !op["path"].is_string())
    {
        return false;
    }
    const std::vector<std::string> names = pointerNames(op["path"].get_ref<const std::string&>());
    // A behaviour's fields are the game's own words, not a component's.
    if (names.empty() || std::find(names.begin(), names.end(), "behaviours") != names.end())
    {
        return false;
    }
    const nlohmann::json& value = op["value"];
    const std::string& last = names.back();
    // A change to what a linked instance further in had changed: the whole list of its
    // changes, one of them, or the value of one. That last comes without the path that says
    // what it is the value of, so the id in it counts whatever it is.
    const std::size_t count = names.size();
    if (last == "overrides")
    {
        return changesName(value, wanted);
    }
    if (count >= 2 && names[count - 2] == "overrides" && isIndex(last))
    {
        return overrideNames(value, wanted);
    }
    if (count >= 3 && last == "value" && names[count - 3] == "overrides" && isIndex(names[count - 2]))
    {
        return isText(value, wanted) || listHolds(value, wanted) || (value.is_structured() && valueNames(value, wanted));
    }
    if (value.is_string())
    {
        if (!isText(value, wanted))
        {
            return false;
        }
        // The id under its own key, or one entry of a list of them.
        if (isNamingKey(last, wanted) || (isIndex(last) && count >= 2 && isListKey(names[count - 2], wanted)))
        {
            return true;
        }
        // The "id" of one of the prefab's objects: the mesh an object draws.
        return wanted.mesh && last == "id" && count >= 3 && isIndex(names[count - 2]) && names[count - 3] == "objects";
    }
    if (isListKey(last, wanted) && listHolds(value, wanted))
    {
        return true;
    }
    // Something whole that was added: a component, a node with what is under it.
    return value.is_structured() && valueNames(value, wanted);
}

// The changes a linked instance holds.
bool changesName(const nlohmann::json& changes, const Wanted& wanted)
{
    if (!changes.is_array())
    {
        return false;
    }
    for (const auto& op : changes)
    {
        if (overrideNames(op, wanted))
        {
            return true;
        }
    }
    return false;
}

bool nodeItselfNames(const nlohmann::json& node, const Wanted& wanted)
{
    if (node.contains("objects") && node["objects"].is_array())
    {
        for (const auto& object : node["objects"])
        {
            if (valueNames(object, wanted))
            {
                return true;
            }
        }
    }
    return node.contains("overrides") && changesName(node["overrides"], wanted);
}

void usersInNodes(const nlohmann::json& node, const Wanted& wanted, const std::string& above, std::vector<std::string>& users)
{
    if (!node.is_object())
    {
        return;
    }
    std::string path = above;
    if (!path.empty())
    {
        path.push_back('/');
    }
    if (node.contains("name") && node["name"].is_string())
    {
        path += node["name"].get_ref<const std::string&>();
    }
    if (nodeItselfNames(node, wanted))
    {
        users.push_back(path);
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (const auto& child : node["children"])
        {
            usersInNodes(child, wanted, path, users);
        }
    }
}

} // namespace

void materialUsersInNodes(
    const nlohmann::json& node,
    const std::string& materialId,
    const std::string& above,
    std::vector<std::string>& users)
{
    if (materialId.empty())
    {
        return;
    }
    const std::vector<std::string> ids{materialId};
    usersInNodes(node, Wanted{false, &ids}, above, users);
}

std::vector<std::string> materialUsersInLibrary(const std::vector<LibraryAsset>& assets, const std::string& materialId)
{
    std::vector<std::string> users;
    if (materialId.empty())
    {
        return users;
    }
    for (const LibraryAsset& asset : assets)
    {
        if (asset.type != "mesh")
        {
            continue;
        }
        // A mesh in one piece that names no material is put in a scene with "<its id>_mat".
        const std::string own =
            asset.materialId.empty() && asset.parts.empty() ? asset.id + "_mat" : asset.materialId;
        bool names = own == materialId ||
                     std::find(asset.materialIds.begin(), asset.materialIds.end(), materialId) != asset.materialIds.end();
        for (const LibraryPart& part : asset.parts)
        {
            names = names || part.materialId == materialId;
        }
        if (names)
        {
            users.push_back(asset.id);
        }
    }
    return users;
}

std::vector<std::string> meshIdsOf(const LibraryAsset& mesh)
{
    std::vector<std::string> ids;
    if (!mesh.id.empty())
    {
        ids.push_back(mesh.id);
    }
    for (const LibraryPart& part : mesh.parts)
    {
        if (!part.meshId.empty() && std::find(ids.begin(), ids.end(), part.meshId) == ids.end())
        {
            ids.push_back(part.meshId);
        }
    }
    return ids;
}

void meshUsersInNodes(
    const nlohmann::json& node,
    const std::vector<std::string>& meshIds,
    const std::string& above,
    std::vector<std::string>& users)
{
    std::vector<std::string> ids;
    for (const std::string& id : meshIds)
    {
        if (!id.empty())
        {
            ids.push_back(id);
        }
    }
    if (ids.empty())
    {
        return;
    }
    usersInNodes(node, Wanted{true, &ids}, above, users);
}
