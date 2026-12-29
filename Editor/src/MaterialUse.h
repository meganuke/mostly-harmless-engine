#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

struct LibraryAsset;

// Who names a material of the project's library: what the editor asks before it deletes one.
// A material is named by a component of a node (a mesh's slots, particles, a terrain, a
// liquid, a rope, a swarm and its other models, a destructible and its inside, ...), by a
// mesh of the library that was cooked with it, and by a prefab's file. What game code asks
// for by its id is not seen here.

// The nodes of a tree that name the material. `node` is a node as a scene or a prefab's file
// writes it: "name", "objects", "children" and, on a linked instance of a prefab, the changes
// it holds under "overrides". Each node found is added to `users` as its path from `node`
// down, names joined by '/', under `above` when that is not empty. The materials of a linked
// instance's prefab are not in its node: they are in the prefab's file.
void materialUsersInNodes(
    const nlohmann::json& node,
    const std::string& materialId,
    const std::string& above,
    std::vector<std::string>& users);

// The ids of the library's meshes cooked with the material: as their one material, on one of
// their slots or on one of their pieces.
std::vector<std::string> materialUsersInLibrary(const std::vector<LibraryAsset>& assets, const std::string& materialId);
