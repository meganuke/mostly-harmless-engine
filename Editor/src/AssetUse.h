#pragma once

#include <nlohmann/json_fwd.hpp>

#include <string>
#include <vector>

struct LibraryAsset;

// Who names a material or a mesh of the project's library: what the editor asks before it
// deletes one. What game code asks for by its id is not seen here.
//
// A material is named by a component of a node (a mesh's slots, particles, a terrain, a
// liquid, a rope, a swarm and its other models, a destructible and its inside, ...), by a
// mesh of the library that was cooked with it, and by a prefab's file.
//
// A mesh is named by a node that draws it (a mesh object, by its "id"), by a component that
// has it as its "mesh" (a collider, particles, a swarm and its other models, a destructible,
// mesh instances, virtual geometry), and by a prefab's file. A model imported in pieces is
// named by the ids of its pieces.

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

// The ids a scene and a prefab name a library mesh by: its own, and those of its pieces.
std::vector<std::string> meshIdsOf(const LibraryAsset& mesh);

// The nodes of a tree that name one of the meshes, as materialUsersInNodes gives those that
// name a material. A change of a linked instance to the "id" of one of its prefab's objects
// counts: what kind of object that is is in the prefab's file, and only a mesh object has one.
void meshUsersInNodes(
    const nlohmann::json& node,
    const std::vector<std::string>& meshIds,
    const std::string& above,
    std::vector<std::string>& users);
