#include "MaterialUse.h"

#include "ProjectLibrary.h"

#include <nlohmann/json.hpp>

#include <algorithm>

namespace
{

bool isText(const nlohmann::json& value, const std::string& text)
{
    return value.is_string() && value.get_ref<const std::string&>() == text;
}

bool listHolds(const nlohmann::json& list, const std::string& text)
{
    if (!list.is_array())
    {
        return false;
    }
    for (const auto& entry : list)
    {
        if (isText(entry, text))
        {
            return true;
        }
    }
    return false;
}

// The keys a component writes a material's id under. A list of them is "materials".
bool isMaterialKey(const std::string& key)
{
    return key == "material" || key == "insideMaterial";
}

bool changesNameMaterial(const nlohmann::json& changes, const std::string& id);

// A component, or anything inside one: a swarm's other models are objects in a list. Or a
// node with what is under it, when a linked instance added one.
bool valueNamesMaterial(const nlohmann::json& value, const std::string& id)
{
    if (value.is_object())
    {
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            const nlohmann::json& held = it.value();
            if (isMaterialKey(it.key()) && isText(held, id))
            {
                return true;
            }
            if (it.key() == "materials" && listHolds(held, id))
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
                if (changesNameMaterial(held, id))
                {
                    return true;
                }
                continue;
            }
            if (held.is_structured() && valueNamesMaterial(held, id))
            {
                return true;
            }
        }
    }
    else if (value.is_array())
    {
        for (const auto& entry : value)
        {
            if (entry.is_structured() && valueNamesMaterial(entry, id))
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
bool overrideNamesMaterial(const nlohmann::json& op, const std::string& id)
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
    // what it is the value of, so the material's id in it counts whatever it is.
    const std::size_t count = names.size();
    if (last == "overrides")
    {
        return changesNameMaterial(value, id);
    }
    if (count >= 2 && names[count - 2] == "overrides" && isIndex(last))
    {
        return overrideNamesMaterial(value, id);
    }
    if (count >= 3 && last == "value" && names[count - 3] == "overrides" && isIndex(names[count - 2]))
    {
        return isText(value, id) || listHolds(value, id) || (value.is_structured() && valueNamesMaterial(value, id));
    }
    if (value.is_string())
    {
        if (!isText(value, id))
        {
            return false;
        }
        // A material of its own, or one entry of a list of them.
        return isMaterialKey(last) || (isIndex(last) && names.size() >= 2 && names[names.size() - 2] == "materials");
    }
    if (last == "materials" && listHolds(value, id))
    {
        return true;
    }
    // Something whole that was added: a component, a node with what is under it.
    return value.is_structured() && valueNamesMaterial(value, id);
}

// The changes a linked instance holds.
bool changesNameMaterial(const nlohmann::json& changes, const std::string& id)
{
    if (!changes.is_array())
    {
        return false;
    }
    for (const auto& op : changes)
    {
        if (overrideNamesMaterial(op, id))
        {
            return true;
        }
    }
    return false;
}

bool nodeItselfNamesMaterial(const nlohmann::json& node, const std::string& id)
{
    if (node.contains("objects") && node["objects"].is_array())
    {
        for (const auto& object : node["objects"])
        {
            if (valueNamesMaterial(object, id))
            {
                return true;
            }
        }
    }
    return node.contains("overrides") && changesNameMaterial(node["overrides"], id);
}

} // namespace

void materialUsersInNodes(
    const nlohmann::json& node,
    const std::string& materialId,
    const std::string& above,
    std::vector<std::string>& users)
{
    if (!node.is_object() || materialId.empty())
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
    if (nodeItselfNamesMaterial(node, materialId))
    {
        users.push_back(path);
    }
    if (node.contains("children") && node["children"].is_array())
    {
        for (const auto& child : node["children"])
        {
            materialUsersInNodes(child, materialId, path, users);
        }
    }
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
