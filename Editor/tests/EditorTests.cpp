// Tests of the editor's own pieces that need neither its window nor the engine: the search
// for who uses a material or a mesh (AssetUse), the connection to a running game (RemoteDebugLink,
// against a game played here), and the agent panel (AgentPanel) drawn with no window
// (UiHarness), with the simulated agent of AgentTests on the other side.
//
//   EditorTests                      runs them
//   EditorTests --pictures <folder>  also writes there what each window looked like

#include "AgentPanel.h"
#include "AssetUse.h"
#include "ProjectLibrary.h"
#include "ProjectFileMove.h"
#include "RemoteDebugLink.h"
#include "RemoteDebugView.h"
#include "UiHarness.h"

#include <imgui.h>
#include <nlohmann/json.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace
{

using json = nlohmann::json;
using Clock = std::chrono::steady_clock;

int g_failed = 0;
int g_checked = 0;

#define CHECK(condition)                                                                    \
    do                                                                                      \
    {                                                                                       \
        ++g_checked;                                                                        \
        if (!(condition))                                                                   \
        {                                                                                   \
            ++g_failed;                                                                     \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                      \
        }                                                                                   \
    } while (false)

std::filesystem::path g_self;
std::filesystem::path g_project;
// Where the windows' pictures are written. Empty: nowhere.
std::filesystem::path g_pictures;

std::filesystem::path selfPath(const std::string& firstArgument)
{
#ifdef _WIN32
    (void)firstArgument;
    wchar_t buffer[4096]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 4096);
    return std::filesystem::path(std::wstring(buffer, length));
#else
    std::error_code ec;
    const std::filesystem::path own = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !own.empty())
    {
        return own;
    }
    return std::filesystem::absolute(firstArgument, ec);
#endif
}

void sleepFor(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

int since(Clock::time_point from)
{
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count());
}

// ---- The editor's search for who uses a material (AssetUse).

std::vector<std::string> materialUsers(const json& node, const std::string& id, const std::string& above = "Root")
{
    std::vector<std::string> found;
    materialUsersInNodes(node, id, above, found);
    return found;
}

json meshNode(const std::string& name, const json& object)
{
    return {{"name", name}, {"position", {0, 0, 0}}, {"objects", json::array({object})}};
}

void testMaterialUse()
{
    using Paths = std::vector<std::string>;
    // One material on a mesh, and a list of them.
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock"}, {"material", "lava"}}), "lava") == Paths{"Root/A"});
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock"}, {"materials", {"stone", "lava"}}}), "lava") == Paths{"Root/A"});
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock"}, {"materials", {"stone", "lava"}}}), "moss").empty());
    // Another id, and the id in other letters, are not it.
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"material", "lava2"}}), "lava").empty());
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"material", "Lava"}}), "lava").empty());
    // No path above: the node's own name.
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"material", "lava"}}), "lava", "") == Paths{"A"});

    // A node that is only named like the material, a mesh with that id, a slot number.
    CHECK(materialUsers(meshNode("lava", {{"type", "mesh"}, {"id", "lava"}, {"material", "stone"}}), "lava").empty());
    CHECK(materialUsers(meshNode("A", {{"type", "videoPlayer"}, {"materialSlot", 3}, {"file", "lava"}}), "lava").empty());
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"material", 5}, {"materials", "lava"}}), "lava").empty());

    // A behaviour's field is the game's own word.
    {
        json node = meshNode("A", {{"type", "mesh"}, {"material", "stone"}});
        node["behaviours"] = json::array({{{"type", "Glow"}, {"fields", {{"material", "lava"}}}}});
        CHECK(materialUsers(node, "lava").empty());
        CHECK(materialUsers(node, "stone") == Paths{"Root/A"});
    }

    // Under other nodes, and more than one of them: each with its path, in the tree's order.
    {
        const json tree = {{"name", "Level"},
                           {"children",
                            json::array({meshNode("Floor", {{"type", "mesh"}, {"material", "stone"}}),
                                         {{"name", "Props"},
                                          {"children",
                                           json::array({meshNode("Pool", {{"type", "liquidSurface"}, {"material", "lava"}}),
                                                        meshNode("Crate", {{"type", "mesh"}, {"material", "wood"}}),
                                                        meshNode("Vent", {{"type", "particles"}, {"material", "lava"}})})}}})}};
        CHECK((materialUsers(tree, "lava") == Paths{"Root/Level/Props/Pool", "Root/Level/Props/Vent"}));
        CHECK(materialUsers(tree, "stone") == Paths{"Root/Level/Floor"});
        CHECK(materialUsers(tree, "glass").empty());
    }

    // Inside a component: a swarm's other models, a destructible's inside.
    CHECK(materialUsers(meshNode("Horde", {{"type", "swarm"}, {"material", "skin"},
                                           {"models", json::array({"zombie_b", {{"mesh", "zombie_c"}, {"material", "lava"}}})}}),
                        "lava") == Paths{"Root/Horde"});
    CHECK(materialUsers(meshNode("Wall", {{"type", "destructible"}, {"materials", {"brick"}}, {"insideMaterial", "lava"}}), "lava") == Paths{"Root/Wall"});
    CHECK(materialUsers(meshNode("Wall", {{"type", "destructible"}, {"materials", {"brick"}}, {"insideMaterial", "lava"}}), "brick") == Paths{"Root/Wall"});

    // A linked instance of a prefab: what it changed.
    const auto linked = [](const json& ops) {
        return json{{"name", "Hut"}, {"prefab", "hut"}, {"position", {1, 0, 0}}, {"overrides", ops}};
    };
    const auto change = [](const std::string& path, const json& value) { return json{{"path", path}, {"value", value}}; };
    CHECK(materialUsers(linked(json::array({change("/children/0/objects/0/material", "lava")})), "lava") == Paths{"Root/Hut"});
    CHECK(materialUsers(linked(json::array({change("/objects/0/materials/1", "lava")})), "lava") == Paths{"Root/Hut"});
    CHECK(materialUsers(linked(json::array({change("/objects/0/materials/-", "lava")})), "lava") == Paths{"Root/Hut"});
    CHECK(materialUsers(linked(json::array({change("/objects/0/materials", {"stone", "lava"})})), "lava") == Paths{"Root/Hut"});
    CHECK(materialUsers(linked(json::array({change("/children/1/objects/2/insideMaterial", "lava")})), "lava") == Paths{"Root/Hut"});
    // A whole component, and a whole node with one under it, that were added.
    CHECK(materialUsers(linked(json::array({change("/objects/-", {{"type", "mesh"}, {"material", "lava"}})})), "lava") == Paths{"Root/Hut"});
    CHECK(materialUsers(
              linked(json::array({change("/children/-",
                                         {{"name", "Extra"}, {"children", json::array({meshNode("Deep", {{"type", "mesh"}, {"material", "lava"}})})}})})),
              "lava") == Paths{"Root/Hut"});
    // Not a material: a name, another list's entry, a behaviour's field, a thing taken out.
    CHECK(materialUsers(linked(json::array({change("/children/0/name", "lava")})), "lava").empty());
    CHECK(materialUsers(linked(json::array({change("/objects/0/tags/1", "lava")})), "lava").empty());
    CHECK(materialUsers(linked(json::array({change("/behaviours/0/fields/material", "lava")})), "lava").empty());
    CHECK(materialUsers(linked(json::array({json{{"path", "/objects/0/material"}, {"remove", true}}})), "lava").empty());
    CHECK(materialUsers(linked(json::array({change("/objects/0/material", "stone")})), "lava").empty());
    // A behaviour of a node that was added whole is the game's own too.
    CHECK(materialUsers(
              linked(json::array({change("/children/-",
                                         {{"name", "Extra"}, {"behaviours", json::array({{{"type", "Glow"}, {"fields", {{"material", "lava"}}}}})}})})),
              "lava").empty());
    // Paths that are no pointer, and things that are no change.
    CHECK(materialUsers(linked(json::array({change("", "lava"), json{{"path", 7}, {"value", "lava"}}, "lava", nullptr})), "lava").empty());

    // A linked instance inside another: the outer one holds what the inner one changed, as a
    // change to the inner one's own list of changes.
    {
        const json innerChange = change("/objects/0/material", "lava");
        // The inner instance had no change in the prefab's file: its list is made whole.
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides", json::array({innerChange}))})), "lava") == Paths{"Root/Hut"});
        // One change more, and one in the place of another.
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/-", innerChange)})), "lava") == Paths{"Root/Hut"});
        CHECK(materialUsers(linked(json::array({change("/children/2/children/0/overrides/1", innerChange)})), "lava") == Paths{"Root/Hut"});
        // Only the value of a change the file already had: the id counts, whatever it is of.
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/0/value", "lava")})), "lava") == Paths{"Root/Hut"});
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/0/value", {"stone", "lava"})})), "lava") == Paths{"Root/Hut"});
        // The path of an inner change, an inner change of something else, one taken out.
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/0/path", "lava")})), "lava").empty());
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/-", change("/name", "lava"))})), "lava").empty());
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/0/value", "stone")})), "lava").empty());
        CHECK(materialUsers(linked(json::array({json{{"path", "/children/0/overrides/0"}, {"remove", true}}})), "lava").empty());
        // An instance added whole, with changes of its own; and one deeper still.
        const json innerNode = {{"name", "Door"}, {"prefab", "door"}, {"overrides", json::array({innerChange})}};
        CHECK(materialUsers(linked(json::array({change("/children/-", innerNode)})), "lava") == Paths{"Root/Hut"});
        CHECK(materialUsers(linked(json::array({change("/children/-", {{"name", "Porch"}, {"children", json::array({innerNode})}})})), "lava") ==
              Paths{"Root/Hut"});
        CHECK(materialUsers(linked(json::array({change("/children/0/overrides/-", change("/children/-", innerNode))})), "lava") == Paths{"Root/Hut"});
        // A linked instance under a node of its own in a prefab's file is a node like any other.
        const json file = {{"name", "Yard"}, {"children", json::array({innerNode})}};
        CHECK(materialUsers(file, "lava", "") == Paths{"Yard/Door"});
    }

    // What is no node tree, and no id.
    CHECK(materialUsers(json(), "lava").empty());
    CHECK(materialUsers(json::array({"lava"}), "lava").empty());
    CHECK(materialUsers(json("lava"), "lava").empty());
    CHECK(materialUsers(json{{"name", 3}, {"objects", "lava"}, {"overrides", "lava"}}, "lava").empty());
    CHECK(materialUsers(meshNode("A", {{"type", "mesh"}, {"material", ""}}), "").empty());

    // The library's meshes.
    {
        std::vector<LibraryAsset> assets;
        const auto add = [&](const std::string& id, const std::string& type) -> LibraryAsset& {
            assets.emplace_back();
            assets.back().id = id;
            assets.back().type = type;
            return assets.back();
        };
        add("rock", "mesh").materialId = "stone";
        add("tower", "mesh").materialIds = {"brick", "lava"};
        {
            LibraryAsset& hero = add("hero", "mesh");
            LibraryPart body;
            body.materialId = "skin";
            LibraryPart sword;
            sword.materialId = "lava";
            hero.parts = {body, sword};
        }
        add("crate", "mesh");
        add("lava", "material");
        add("stone", "material").materialId = "lava";
        add("hut", "prefab").materialId = "lava";
        CHECK((materialUsersInLibrary(assets, "lava") == Paths{"tower", "hero"}));
        CHECK(materialUsersInLibrary(assets, "stone") == Paths{"rock"});
        CHECK(materialUsersInLibrary(assets, "skin") == Paths{"hero"});
        // A mesh in one piece that names none is placed with "<id>_mat"; one in pieces is not.
        CHECK(materialUsersInLibrary(assets, "crate_mat") == Paths{"crate"});
        CHECK(materialUsersInLibrary(assets, "hero_mat").empty());
        CHECK(materialUsersInLibrary(assets, "rock_mat").empty());
        CHECK(materialUsersInLibrary(assets, "glass").empty());
        CHECK(materialUsersInLibrary(assets, "").empty());
    }
}

// ---- And for who uses a mesh.

std::vector<std::string> meshUsers(const json& node, const std::vector<std::string>& ids, const std::string& above = "Root")
{
    std::vector<std::string> found;
    meshUsersInNodes(node, ids, above, found);
    return found;
}

void testMeshUse()
{
    using Paths = std::vector<std::string>;
    using Ids = std::vector<std::string>;
    // The node that draws the mesh names it by the "id" of its mesh object.
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock"}, {"material", "lava"}}), Ids{"rock"}) == Paths{"Root/A"});
    CHECK(meshUsers(meshNode("A", {{"type", "Mesh"}, {"id", "rock"}}), Ids{"rock"}) == Paths{"Root/A"});
    // Another id, the id in other letters, a material of that name and an object of another
    // kind with that id are not it.
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock2"}}), Ids{"rock"}).empty());
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", "Rock"}}), Ids{"rock"}).empty());
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", "stone"}, {"material", "rock"}, {"materials", {"rock"}}}), Ids{"rock"}).empty());
    CHECK(meshUsers(meshNode("A", {{"type", "sound"}, {"id", "rock"}}), Ids{"rock"}).empty());
    CHECK(meshUsers(meshNode("A", {{"id", "rock"}}), Ids{"rock"}).empty());
    // A node only named like the mesh, and no ids at all.
    CHECK(meshUsers(meshNode("rock", {{"type", "mesh"}, {"id", "stone"}}), Ids{"rock"}).empty());
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock"}}), Ids{}).empty());
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", ""}}), Ids{""}).empty());
    // No path above: the node's own name.
    CHECK(meshUsers(meshNode("A", {{"type", "mesh"}, {"id", "rock"}}), Ids{"rock"}, "") == Paths{"A"});

    // A component that has it as its mesh: a collider, mesh instances, a swarm, and the
    // swarm's other models, written as ids and as components of their own.
    CHECK(meshUsers(meshNode("Wall", {{"type", "collider"}, {"shape", "mesh"}, {"mesh", "rock"}}), Ids{"rock"}) == Paths{"Root/Wall"});
    CHECK(meshUsers(meshNode("Wall", {{"type", "collider"}, {"shape", "mesh"}, {"mesh", "stone"}}), Ids{"rock"}).empty());
    // The shape of a collider is a word of its own, not a mesh's id.
    CHECK(meshUsers(meshNode("Wall", {{"type", "collider"}, {"shape", "mesh"}, {"mesh", "stone"}}), Ids{"mesh"}).empty());
    CHECK(meshUsers(meshNode("Field", {{"type", "meshInstances"}, {"mesh", "rock"}, {"material", "lava"}}), Ids{"rock"}) == Paths{"Root/Field"});
    CHECK(meshUsers(meshNode("Horde", {{"type", "swarm"}, {"mesh", "walker"}, {"variants", {"runner", "rock"}}}), Ids{"rock"}) == Paths{"Root/Horde"});
    CHECK(meshUsers(
              meshNode("Horde", {{"type", "swarm"}, {"mesh", "walker"}, {"variants", json::array({{{"mesh", "rock"}, {"material", "lava"}}})}}),
              Ids{"rock"}) == Paths{"Root/Horde"});
    CHECK(meshUsers(meshNode("Horde", {{"type", "swarm"}, {"mesh", "walker"}, {"variants", {"runner"}}}), Ids{"rock"}).empty());

    // A model in pieces is named by the ids of its pieces: any of them is a use.
    {
        LibraryAsset hero;
        hero.id = "hero";
        hero.type = "mesh";
        LibraryPart body;
        body.meshId = "hero_body";
        LibraryPart sword;
        sword.meshId = "hero_sword";
        LibraryPart again;
        again.meshId = "hero_body";
        LibraryPart none;
        hero.parts = {body, sword, again, none};
        const Ids ids = meshIdsOf(hero);
        CHECK(ids == (Ids{"hero", "hero_body", "hero_sword"}));
        CHECK(meshUsers(meshNode("Arm", {{"type", "mesh"}, {"id", "hero_sword"}}), ids) == Paths{"Root/Arm"});
        CHECK(meshUsers(meshNode("Arm", {{"type", "mesh"}, {"id", "villain_sword"}}), ids).empty());
        LibraryAsset rock;
        rock.id = "rock";
        CHECK(meshIdsOf(rock) == Ids{"rock"});
    }

    // Under other nodes: each user by its path, and a parent that draws nothing is not one.
    {
        json tree = meshNode("Level", {{"type", "light"}});
        tree["children"] = json::array({meshNode("A", {{"type", "mesh"}, {"id", "rock"}}), meshNode("B", {{"type", "mesh"}, {"id", "stone"}})});
        tree["children"][1]["children"] = json::array({meshNode("C", {{"type", "collider"}, {"shape", "mesh"}, {"mesh", "rock"}})});
        CHECK(meshUsers(tree, Ids{"rock"}) == (Paths{"Root/Level/A", "Root/Level/B/C"}));
        CHECK(meshUsers(tree, Ids{"stone"}) == Paths{"Root/Level/B"});
    }

    // A behaviour's fields are the game's own words.
    {
        json node = meshNode("A", {{"type", "mesh"}, {"id", "stone"}});
        node["behaviours"] = json::array({{{"type", "game.spawner"}, {"fields", {{"mesh", "rock"}, {"id", "rock"}}}}});
        CHECK(meshUsers(node, Ids{"rock"}).empty());
    }

    // A linked instance of a prefab: what it changed.
    const auto linked = [](const json& changes) {
        return json{{"name", "Inst"}, {"prefab", "crate"}, {"overrides", changes}};
    };
    const auto change = [](const std::string& path, const json& value) { return json{{"path", path}, {"value", value}}; };
    // The mesh one of its objects draws, a component's mesh, one of a swarm's models and
    // the whole list of them.
    CHECK(meshUsers(linked(json::array({change("/objects/0/id", "rock")})), Ids{"rock"}) == Paths{"Root/Inst"});
    CHECK(meshUsers(linked(json::array({change("/children/2/objects/1/mesh", "rock")})), Ids{"rock"}) == Paths{"Root/Inst"});
    CHECK(meshUsers(linked(json::array({change("/objects/0/variants/1", "rock")})), Ids{"rock"}) == Paths{"Root/Inst"});
    CHECK(meshUsers(linked(json::array({change("/objects/0/variants", {"runner", "rock"})})), Ids{"rock"}) == Paths{"Root/Inst"});
    // A component added whole, and a node added whole with one under it.
    CHECK(meshUsers(linked(json::array({change("/objects/-", {{"type", "mesh"}, {"id", "rock"}})})), Ids{"rock"}) == Paths{"Root/Inst"});
    {
        json added = meshNode("New", {{"type", "light"}});
        added["children"] = json::array({meshNode("Deep", {{"type", "collider"}, {"shape", "mesh"}, {"mesh", "rock"}})});
        CHECK(meshUsers(linked(json::array({change("/children/-", added)})), Ids{"rock"}) == Paths{"Root/Inst"});
    }
    // What does not count: the node's name, another key with that text, an id that is not
    // an object's, a behaviour's field, a change that takes something out, another mesh.
    CHECK(meshUsers(linked(json::array({change("/name", "rock")})), Ids{"rock"}).empty());
    CHECK(meshUsers(linked(json::array({change("/objects/0/material", "rock")})), Ids{"rock"}).empty());
    CHECK(meshUsers(linked(json::array({change("/objects/0/clip", "rock")})), Ids{"rock"}).empty());
    CHECK(meshUsers(linked(json::array({change("/id", "rock")})), Ids{"rock"}).empty());
    CHECK(meshUsers(linked(json::array({change("/behaviours/0/fields/mesh", "rock")})), Ids{"rock"}).empty());
    CHECK(meshUsers(linked(json::array({json{{"path", "/objects/0/mesh"}, {"remove", true}}})), Ids{"rock"}).empty());
    CHECK(meshUsers(linked(json::array({change("/objects/0/id", "stone")})), Ids{"rock"}).empty());
    // A linked instance inside another: a change to what the inner one had changed.
    CHECK(meshUsers(
              linked(json::array({change("/children/0/overrides", json::array({change("/objects/0/id", "rock")}))})), Ids{"rock"}) ==
          Paths{"Root/Inst"});
    CHECK(meshUsers(linked(json::array({change("/children/0/overrides/0", change("/objects/0/mesh", "rock"))})), Ids{"rock"}) == Paths{"Root/Inst"});
    CHECK(meshUsers(linked(json::array({change("/children/0/overrides/0/value", "rock")})), Ids{"rock"}) == Paths{"Root/Inst"});
    CHECK(meshUsers(linked(json::array({change("/children/0/overrides/0", change("/name", "rock"))})), Ids{"rock"}).empty());
    // And a linked instance that a node of a scene has under it.
    {
        json parent = meshNode("Yard", {{"type", "light"}});
        parent["children"] = json::array({linked(json::array({change("/objects/0/id", "rock")}))});
        CHECK(meshUsers(parent, Ids{"rock"}) == Paths{"Root/Yard/Inst"});
    }
    // A prefab's file is a node: read with no path above it.
    CHECK(meshUsers(meshNode("Crate", {{"type", "mesh"}, {"id", "rock"}}), Ids{"rock"}, "") == Paths{"Crate"});
}

// ---- A file of the project moved or renamed, and the JSON files that name it (ProjectFileMove).

void testProjectFileMove()
{
    namespace fs = std::filesystem;
    const fs::path root = g_project.parent_path() / "moved project";
    std::error_code ec;
    fs::remove_all(root, ec);
    const auto write = [&](const char* relative, const std::string& text) {
        const fs::path file = root / fs::u8path(relative);
        fs::create_directories(file.parent_path(), ec);
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << text;
    };
    const auto read = [&](const char* relative) {
        std::ifstream in(root / fs::u8path(relative), std::ios::binary);
        std::ostringstream text;
        text << in.rdbuf();
        return text.str();
    };
    const auto there = [&](const char* relative) { return fs::is_regular_file(root / fs::u8path(relative), ec); };
    // A library that names the picture with either slash, the original it came from, a scene
    // beside it, a scene in a folder that names it from there and from the project's folder,
    // and code that names it.
    const std::string library = "{\n  \"scenes\": [\"scene.json\", \"levels/two.json\"],\n  \"assets\": [\n"
                                "    {\"id\": \"Stone\", \"type\": \"texture\", \"file\": \"tex/stone.png\", \"source\": \"Source/stone.tga\"},\n"
                                "    {\"id\": \"Wall\",   \"type\": \"material\", \"textures\": {\"albedo\": \"tex\\\\stone.png\"}},\n"
                                "    {\"id\": \"Box\", \"type\": \"mesh\", \"file\": \"meshes/box.mhmesh\"}\n  ]\n}\n";
    write("project.json", library);
    write("scene.json", "{\"assets\": [{\"id\": \"S\", \"type\": \"material\", \"textures\": {\"albedo\": \"tex/stone.png\"}}], \"nodes\": [{\"name\": \"stone.png\"}]}");
    write("levels/two.json", "{\"nodes\": [{\"objects\": [{\"type\": \"sprite\", \"image\": \"../tex/stone.png\"}, {\"type\": \"sprite\", \"image\": \"tex/stone.png\"}]}]}");
    write("levels/broken.json", "{\"image\": \"tex/stone.png\"");
    write("ui/menu.json", "{\"widgets\": []}");
    write("tex/stone.png", "picture");
    write("tex/stone.png.bc7s.dds", "colour copy");
    write("tex/stone.png.bc7l.dds", "data copy");
    write("tex/other.png", "another");
    write("meshes/box.mhmesh", "mesh");
    write("meshes/box.mhvmesh", "clusters");
    write("Source/stone.tga", "original");
    write("Behaviours/Game.cpp", "auto a = load(\"tex/stone.png\");\n");
    write("Behaviours/Other.cpp", "auto b = load(\"tex/other.png\");\n");
    write("Behaviours/build/Made.cpp", "auto c = load(\"tex/stone.png\");\n");
    write("Build/Windows/scene.json", "{\"image\": \"tex/stone.png\"}");
    fs::create_directories(root / "art", ec);

    // What is refused, and changes nothing.
    const auto refused = [&](const char* from, const char* to) {
        const ProjectFileMove result = moveProjectFile(root, from, to);
        return !result.ok && !result.error.empty() && result.error == checkProjectFileMove(root, from, to) && result.rewritten.empty();
    };
    CHECK(refused("project.json", "library.json") && refused("scene.json", "main.json") && refused("tex/other.png", "project.json"));
    CHECK(refused("tex/stone.png", "../stone.png") && refused("../x.png", "tex/x.png") && refused("", "tex/x.png") && refused("tex/stone.png", ""));
    CHECK(refused("tex/stone.png", "Source/stone.png") && refused("Source/stone.tga", "tex/stone.tga") && refused("Build/Windows/scene.json", "Build/Windows/s.json"));
    CHECK(refused("tex/stone.png", ".hidden/stone.png") && refused("Behaviours/Game.cpp", "Behaviours/Main.cpp"));
    CHECK(refused("tex/missing.png", "tex/there.png") && refused("tex", "pictures") && refused("tex/stone.png", "tex/other.png"));
    CHECK(refused("tex/stone.png", "nowhere/stone.png") && refused("tex/stone.png", "tex/stone.jpg") && refused("tex/stone.png", "tex/STONE.png"));
    // A scene is renamed where it is, and not moved to another folder.
    CHECK(refused("levels/two.json", "art/two.json") && refused("ui/menu.json", "menu.json"));
    // The mesh's virtualized form would land on a file that is there.
    write("meshes/crate.mhvmesh", "taken");
    CHECK(refused("meshes/box.mhmesh", "meshes/crate.mhmesh"));
    fs::remove(root / "meshes" / "crate.mhvmesh", ec);
    CHECK(there("tex/stone.png") && read("project.json") == library && checkProjectFileMove(root, "tex/stone.png", "tex/rock.png").empty());

    // ---- Renamed: the file and its compressed copies go, and every JSON names it anew, from
    // the folder it named it from, with the rest of each file as it was.
    {
        const ProjectFileMove result = moveProjectFile(root, "tex\\stone.png", "tex/rock.png");
        CHECK(result.ok && result.error.empty() && result.references == 5);
        CHECK((result.rewritten == std::vector<std::string>{"levels/two.json", "project.json", "scene.json"}));
        CHECK((result.alsoMoved == std::vector<std::string>{"tex/rock.png.bc7s.dds", "tex/rock.png.bc7l.dds"}));
        // The code that names it is told of, the built copy and the other file are not.
        CHECK((result.code == std::vector<std::string>{"Behaviours/Game.cpp"}));
        CHECK(!there("tex/stone.png") && !there("tex/stone.png.bc7s.dds") && read("tex/rock.png") == "picture" && read("tex/rock.png.bc7l.dds") == "data copy");
        std::string expected = library;
        expected.replace(expected.find("\"tex/stone.png\""), 15, "\"tex/rock.png\"");
        expected.replace(expected.find("\"tex\\\\stone.png\""), 16, "\"tex/rock.png\"");
        CHECK(read("project.json") == expected);
        CHECK(read("scene.json") == "{\"assets\": [{\"id\": \"S\", \"type\": \"material\", \"textures\": {\"albedo\": \"tex/rock.png\"}}], \"nodes\": [{\"name\": \"stone.png\"}]}");
        CHECK(read("levels/two.json") ==
              "{\"nodes\": [{\"objects\": [{\"type\": \"sprite\", \"image\": \"../tex/rock.png\"}, {\"type\": \"sprite\", \"image\": \"tex/rock.png\"}]}]}");
        // What is not JSON, what cannot be read as JSON and what is in a built package are as they were.
        CHECK(read("levels/broken.json") == "{\"image\": \"tex/stone.png\"" && read("Build/Windows/scene.json") == "{\"image\": \"tex/stone.png\"}");
        CHECK(read("Behaviours/Game.cpp") == "auto a = load(\"tex/stone.png\");\n" && read("Source/stone.tga") == "original");
    }
    // ---- Moved to another folder: each JSON names it from where that JSON is.
    {
        const ProjectFileMove result = moveProjectFile(root, "tex/rock.png", "art/rock.png");
        CHECK(result.ok && result.references == 5 && result.alsoMoved.size() == 2u && result.code.empty());
        CHECK(there("art/rock.png") && there("art/rock.png.bc7s.dds") && !there("tex/rock.png"));
        CHECK(read("levels/two.json") ==
              "{\"nodes\": [{\"objects\": [{\"type\": \"sprite\", \"image\": \"../art/rock.png\"}, {\"type\": \"sprite\", \"image\": \"art/rock.png\"}]}]}");
        const json parsed = json::parse(read("project.json"), nullptr, false);
        CHECK(parsed.is_object() && parsed["assets"][0]["file"] == "art/rock.png" && parsed["assets"][1]["textures"]["albedo"] == "art/rock.png");
        CHECK(parsed.is_object() && parsed["assets"][0]["source"] == "Source/stone.tga");
    }
    // ---- A mesh takes its virtualized form with it.
    {
        const ProjectFileMove result = moveProjectFile(root, "meshes/box.mhmesh", "meshes/crate.mhmesh");
        CHECK(result.ok && result.references == 1 && (result.alsoMoved == std::vector<std::string>{"meshes/crate.mhvmesh"}));
        CHECK(there("meshes/crate.mhmesh") && read("meshes/crate.mhvmesh") == "clusters" && !there("meshes/box.mhvmesh"));
        CHECK(json::parse(read("project.json"), nullptr, false)["assets"][2]["file"] == "meshes/crate.mhmesh");
    }
    // ---- A scene renamed in its folder: the project's list of scenes follows.
    {
        const ProjectFileMove result = moveProjectFile(root, "levels/two.json", "levels/three.json");
        CHECK(result.ok && result.references == 1 && (result.rewritten == std::vector<std::string>{"project.json"}));
        CHECK(there("levels/three.json") && !there("levels/two.json"));
        CHECK(json::parse(read("project.json"), nullptr, false)["scenes"][1] == "levels/three.json");
    }
    // ---- A JSON that writes the name another way (a slash written as \/) is written again
    // whole, with the name changed all the same; and one that names itself is found by its new name.
    {
        write("ui/menu.json", "{\"widgets\": [{\"image\": \"art\\/rock.png\"}], \"self\": \"ui/menu.json\", \"keep\": 1.5}");
        ProjectFileMove result = moveProjectFile(root, "art/rock.png", "art/slate.png");
        CHECK(result.ok && result.references == 6);
        json menu = json::parse(read("ui/menu.json"), nullptr, false);
        CHECK(menu.is_object() && menu["widgets"][0]["image"] == "art/slate.png" && menu["keep"] == 1.5 && menu["self"] == "ui/menu.json");
        result = moveProjectFile(root, "ui/menu.json", "ui/main.json");
        menu = json::parse(read("ui/main.json"), nullptr, false);
        CHECK(result.ok && (result.rewritten == std::vector<std::string>{"ui/main.json"}) && !there("ui/menu.json") && menu["self"] == "ui/main.json");
    }
    // A file nothing names: moved, and nothing is rewritten.
    {
        const ProjectFileMove result = moveProjectFile(root, "tex/other.png", "art/other.png");
        CHECK(result.ok && result.references == 0 && result.rewritten.empty() && result.alsoMoved.empty() &&
              (result.code == std::vector<std::string>{"Behaviours/Other.cpp"}));
    }
    fs::remove_all(root, ec);
}

// ---- The connection to a running game (RemoteDebugLink), against a game played here.

#ifdef _WIN32
using Socket = SOCKET;
const Socket kNoSocket = INVALID_SOCKET;
void closeNow(Socket socket)
{
    closesocket(socket);
}
#else
using Socket = int;
const Socket kNoSocket = -1;
void closeNow(Socket socket)
{
    ::close(socket);
}
#endif

bool readable(Socket socket, int milliseconds)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(socket, &set);
    timeval timeout{};
    timeout.tv_sec = milliseconds / 1000;
    timeout.tv_usec = (milliseconds % 1000) * 1000;
    return ::select(static_cast<int>(socket) + 1, &set, nullptr, nullptr, &timeout) > 0;
}

// A game's debug port played by a thread: one client at a time, one line of JSON a request,
// and for each request what `answer` says to do.
class FakeGame
{
public:
    // One thing done about a request: a wait, then some text sent, then maybe the client let go of.
    struct Step
    {
        int waitMs = 0;
        std::string send;
        bool leave = false;
    };

    // What the game does with a request. Without one, it answers ok with the request's type.
    std::function<std::vector<Step>(const json& request)> answer;

    ~FakeGame()
    {
        stop();
    }

    bool start()
    {
#ifdef _WIN32
        WSADATA data{};
        if (WSAStartup(MAKEWORD(2, 2), &data) != 0)
        {
            return false;
        }
        m_network = true;
#endif
        m_listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (m_listener == kNoSocket)
        {
            return false;
        }
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = 0;
        ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        if (::bind(m_listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || ::listen(m_listener, 4) != 0)
        {
            return false;
        }
#ifdef _WIN32
        int length = sizeof(address);
#else
        socklen_t length = sizeof(address);
#endif
        if (::getsockname(m_listener, reinterpret_cast<sockaddr*>(&address), &length) != 0)
        {
            return false;
        }
        m_port = ntohs(address.sin_port);
        m_thread = std::thread([this]() { serve(); });
        return true;
    }

    void stop()
    {
        m_stop = true;
        if (m_thread.joinable())
        {
            m_thread.join();
        }
        if (m_listener != kNoSocket)
        {
            closeNow(m_listener);
            m_listener = kNoSocket;
        }
#ifdef _WIN32
        if (m_network)
        {
            WSACleanup();
            m_network = false;
        }
#endif
    }

    int port() const { return m_port; }

    // How many requests of that type have come.
    int count(const std::string& type)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        int found = 0;
        for (const std::string& seen : m_types)
        {
            found += seen == type ? 1 : 0;
        }
        return found;
    }

    static std::string ok(const json& request)
    {
        return json{{"status", "ok"}, {"id", request.value("id", 0)}, {"type", request.value("type", std::string())}}.dump() + "\n";
    }

private:
    void serve()
    {
        while (!m_stop)
        {
            if (!readable(m_listener, 20))
            {
                continue;
            }
            const Socket client = ::accept(m_listener, nullptr, nullptr);
            if (client == kNoSocket)
            {
                continue;
            }
            talk(client);
            closeNow(client);
        }
    }

    // False when the client is to be let go of.
    bool act(Socket client, const json& request)
    {
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_types.push_back(request.value("type", std::string()));
        }
        const std::vector<Step> steps = answer ? answer(request) : std::vector<Step>{Step{0, ok(request), false}};
        for (const Step& step : steps)
        {
            // By the clock: a sleep of a few milliseconds may last three times as long.
            const Clock::time_point from = Clock::now();
            while (since(from) < step.waitMs && !m_stop)
            {
                sleepFor(1);
            }
            if (!step.send.empty())
            {
                ::send(client, step.send.data(), static_cast<int>(step.send.size()), 0);
            }
            if (step.leave)
            {
                return false;
            }
        }
        return true;
    }

    void talk(Socket client)
    {
        std::string buffer;
        while (!m_stop)
        {
            if (!readable(client, 20))
            {
                continue;
            }
            char chunk[2048];
            const int n = static_cast<int>(::recv(client, chunk, sizeof(chunk), 0));
            if (n <= 0)
            {
                return;
            }
            buffer.append(chunk, chunk + n);
            for (std::size_t end = buffer.find('\n'); end != std::string::npos; end = buffer.find('\n'))
            {
                const json request = json::parse(buffer.substr(0, end), nullptr, false);
                buffer.erase(0, end + 1);
                if (request.is_object() && !act(client, request))
                {
                    return;
                }
            }
        }
    }

    Socket m_listener = kNoSocket;
    int m_port = 0;
    std::thread m_thread;
    std::atomic<bool> m_stop{false};
    std::mutex m_mutex;
    std::vector<std::string> m_types;
#ifdef _WIN32
    bool m_network = false;
#endif
};

// Reads what the game sends, as the panel does once a frame, until it is back or gone.
bool waitForGame(RemoteDebugLink& link, int milliseconds = 5000)
{
    const Clock::time_point from = Clock::now();
    while (link.awaitingGame && link.hasSocket() && since(from) < milliseconds)
    {
        link.pumpAwaitGame(Clock::now());
        sleepFor(5);
    }
    return !link.awaitingGame && link.hasSocket();
}

void testRemoteDebugLink()
{
    using Step = FakeGame::Step;
    FakeGame game;
    // A game that takes a while to say it is there, as one that reads a scene does.
    std::atomic<bool> slowPing{false};
    // How many times it was told to read dropped.json.
    std::atomic<int> droppedAsked{0};
    game.answer = [&slowPing, &droppedAsked](const json& request) {
        const std::string type = request.value("type", std::string());
        const std::string ok = FakeGame::ok(request);
        const std::string givenUp = json{{"status", "error"}, {"message", "debug_timeout"}, {"id", request.value("id", 0)}}.dump() + "\n";
        if (type == "ping" && slowPing)
        {
            return std::vector<Step>{Step{300, ok, false}};
        }
        if (type == "slower")
        {
            // Busy for longer than a request waits.
            return std::vector<Step>{Step{1100, ok, false}};
        }
        if (type == "reload_scene")
        {
            const std::string scene = request.value("scene", std::string("level.json"));
            const std::string reloading = json{{"status", "ok"}, {"reloading", scene}}.dump() + "\n";
            if (scene == "late.json")
            {
                // Taken late: busy first, then the scene is read.
                return std::vector<Step>{Step{400, reloading, false}};
            }
            if (scene == "dropped.json" && droppedAsked++ == 0)
            {
                // Not taken the first time: its port gives the request up.
                return std::vector<Step>{Step{400, givenUp, false}};
            }
            if (scene == "missing.json")
            {
                return std::vector<Step>{Step{0, json{{"status", "ok"}, {"error", "scene_not_found"}}.dump() + "\n", false}};
            }
            return std::vector<Step>{Step{0, reloading, false}};
        }
        if (type == "slow")
        {
            // Busy for a while with something of its own, then the answer.
            return std::vector<Step>{Step{700, ok, false}};
        }
        if (type == "stuck")
        {
            // Busy for longer than its port waits: the port says so, as the game's does.
            return std::vector<Step>{
                Step{400, json{{"status", "error"}, {"message", "debug_timeout"}, {"id", request.value("id", 0)}}.dump() + "\n", false}};
        }
        if (type == "stuck-halves")
        {
            // The same, said in two pieces.
            const std::string busy = json{{"status", "error"}, {"message", "debug_timeout"}, {"id", request.value("id", 0)}}.dump() + "\n";
            return std::vector<Step>{Step{0, busy.substr(0, busy.size() / 2), false}, Step{500, busy.substr(busy.size() / 2), false}};
        }
        if (type == "halves")
        {
            // Half of the answer in time, the rest late.
            return std::vector<Step>{Step{0, ok.substr(0, ok.size() / 2), false}, Step{600, ok.substr(ok.size() / 2), false}};
        }
        if (type == "leave")
        {
            return std::vector<Step>{Step{400, std::string(), true}};
        }
        if (type == "drop")
        {
            return std::vector<Step>{Step{0, std::string(), true}};
        }
        if (type == "refuse")
        {
            return std::vector<Step>{Step{0, json{{"status", "error"}, {"message", "bad_thing"}, {"id", request.value("id", 0)}}.dump() + "\n", false}};
        }
        return std::vector<Step>{Step{0, ok, false}};
    };
    CHECK(game.start());

    json response;
    std::string error;
    const json stats = {{"type", "stats"}};
    {
        // A game that answers: connected, and each request has its own answer.
        RemoteDebugLink link;
        CHECK(!link.request(stats, response, error) && error == "not_connected");
        CHECK(link.connectTo(game.port(), 1000));
        CHECK(link.connected && link.hasSocket() && !link.awaitingGame);
        CHECK(link.status == "Connected to 127.0.0.1:" + std::to_string(game.port()));
        CHECK(game.count("ping") == 1);
        CHECK(link.request(stats, response, error) && response.value("type", std::string()) == "stats");
        CHECK(link.request({{"type", "frame"}}, response, error) && response.value("type", std::string()) == "frame");
        // The game's own error is the request's, and changes nothing of the connection.
        CHECK(!link.request({{"type", "refuse"}}, response, error) && error == "bad_thing");
        CHECK(link.connected && !link.awaitingGame);

        // A game busy with something of its own for longer than the request waits. The
        // connection stays, and the game is waited for from then on.
        Clock::time_point from = Clock::now();
        CHECK(!link.request({{"type", "slow"}}, response, error, 150));
        CHECK(error == "debug_timeout");
        CHECK(since(from) >= 140 && since(from) < 600);
        CHECK(link.connected && link.hasSocket() && link.awaitingGame && link.gameBusy && !link.gameCameBack);
        // A request made meanwhile waits its own time and is not sent.
        from = Clock::now();
        CHECK(!link.request(stats, response, error, 60) && error == "game_loading");
        CHECK(since(from) >= 50 && link.connected && link.awaitingGame);
        // Reading what has come stops the editor for no time at all.
        from = Clock::now();
        CHECK(!link.pumpAwaitGame(Clock::now()));
        CHECK(since(from) < 100);
        CHECK(waitForGame(link));
        CHECK(link.gameCameBack && !link.gameBusy && link.connected);
        link.gameCameBack = false;
        sleepFor(60);
        CHECK(game.count("stats") == 1);
        // The late answer was the slow request's: the next request gets its own.
        CHECK(link.request(stats, response, error) && response.value("type", std::string()) == "stats");
        CHECK(link.request({{"type", "frame"}}, response, error) && response.value("type", std::string()) == "frame");

        // Half an answer in time and the rest late: the same, and the line is not read as two.
        CHECK(!link.request({{"type", "halves"}}, response, error, 150) && error == "debug_timeout");
        CHECK(link.connected && link.awaitingGame && link.gameBusy);
        CHECK(waitForGame(link) && link.gameCameBack);
        link.gameCameBack = false;
        CHECK(link.request(stats, response, error) && response.value("type", std::string()) == "stats");

        // Busy for longer than the game's own port waits for its game: the port says so, and
        // the game is asked again whether it is there.
        const int pings = game.count("ping");
        CHECK(!link.request({{"type", "stuck"}}, response, error, 150) && error == "debug_timeout");
        CHECK(waitForGame(link) && link.gameCameBack && !link.gameBusy);
        CHECK(game.count("ping") == pings + 1);
        link.gameCameBack = false;
        CHECK(link.request(stats, response, error) && response.value("type", std::string()) == "stats");
        // And when half of what the port says came before the request gave up.
        CHECK(!link.request({{"type", "stuck-halves"}}, response, error, 150) && error == "debug_timeout");
        CHECK(waitForGame(link) && link.gameCameBack && !link.gameBusy);
        CHECK(game.count("ping") == pings + 2);
        link.gameCameBack = false;
        CHECK(link.request(stats, response, error) && response.value("type", std::string()) == "stats");

        // A scene the game was told to read again: the same wait, and not a busy game.
        CHECK(link.request({{"type", "reload_scene"}}, response, error, 3000) && response.value("reloading", std::string()) == "level.json");
        CHECK(link.awaitingGame && !link.gameBusy);
        CHECK(waitForGame(link) && link.gameCameBack && !link.gameBusy);
        link.gameCameBack = false;

        // A game that goes away while it is waited for.
        CHECK(!link.request({{"type", "leave"}}, response, error, 150) && error == "debug_timeout" && link.connected);
        CHECK(!waitForGame(link));
        CHECK(!link.connected && !link.hasSocket() && !link.awaitingGame && !link.gameBusy);
        CHECK(link.status == "The game closed the connection");
        CHECK(!link.request(stats, response, error) && error == "not_connected");

        // And one that goes away with a request unanswered: known at once, not at the timeout.
        CHECK(link.connectTo(game.port(), 1000));
        from = Clock::now();
        CHECK(!link.request({{"type", "drop"}}, response, error, 2000) && error == "not_connected");
        CHECK(since(from) < 1500 && !link.connected && !link.hasSocket());

        // Closed by the editor: nothing is waited for any more.
        CHECK(link.connectTo(game.port(), 1000));
        CHECK(!link.request({{"type", "slow"}}, response, error, 100) && link.awaitingGame);
        link.reloadQueued = true;
        link.reloadQueuedScene = "level.json";
        link.closeSocket();
        CHECK(!link.connected && !link.awaitingGame && !link.gameBusy && !link.reloadQueued && link.reloadQueuedScene.empty());
    }
    {
        // ---- A request that is posted is not waited for: its answer is taken when it has come.
        RemoteDebugLink link;
        json asked;
        json answer;
        // The game may still be busy with the last request of the connection that was
        // closed: it takes this one when it is done with that.
        bool taken = false;
        for (int tries = 0; tries < 8 && !taken; ++tries)
        {
            taken = link.connectTo(game.port(), 1000);
        }
        CHECK(taken);
        CHECK(!link.takeAnswer(asked, answer));
        Clock::time_point from = Clock::now();
        CHECK(link.post(stats));
        CHECK(since(from) < 100 && link.awaitingGame && !link.notAnswering() && !link.gameBusy);
        // One at a time.
        CHECK(!link.post({{"type", "frame"}}));
        CHECK(waitForGame(link) && !link.gameCameBack && !link.gameBusy);
        CHECK(link.takeAnswer(asked, answer) && asked == stats && answer.value("type", std::string()) == "stats");
        CHECK(!link.takeAnswer(asked, answer));
        // A request made while a posted one is on its way has its own answer, and the
        // posted one's is still given.
        CHECK(link.post(stats));
        CHECK(link.request({{"type", "frame"}}, response, error) && response.value("type", std::string()) == "frame");
        CHECK(link.takeAnswer(asked, answer) && asked == stats && answer.value("type", std::string()) == "stats" && !link.gameCameBack);

        // Posted to a game slow to answer: nothing is stopped. Once it has been on its way
        // for as long as a request waits, the game is one that does not answer; and its
        // answer, when it comes, is given.
        from = Clock::now();
        CHECK(link.post({{"type", "slower"}}));
        int longest = 0;
        while (link.awaitingGame && !link.gameBusy && since(from) < 3000)
        {
            const Clock::time_point before = Clock::now();
            link.pumpAwaitGame(Clock::now());
            longest = std::max(longest, since(before));
            sleepFor(5);
        }
        CHECK(link.gameBusy && link.notAnswering() && since(from) >= 700 && since(from) < 1050 && longest < 100);
        CHECK(waitForGame(link) && link.gameCameBack && !link.gameBusy);
        link.gameCameBack = false;
        CHECK(link.takeAnswer(asked, answer) && asked.value("type", std::string()) == "slower" && answer.value("type", std::string()) == "slower");
        // So is the answer to a request that was waited for and came too late for it.
        CHECK(!link.request({{"type", "slow"}}, response, error, 150) && error == "debug_timeout" && link.notAnswering());
        CHECK(waitForGame(link) && link.gameCameBack);
        link.gameCameBack = false;
        CHECK(link.takeAnswer(asked, answer) && asked.value("type", std::string()) == "slow" && answer.value("type", std::string()) == "slow");

        // ---- The game's port gives a request up before this end does: the game is busy,
        // as when this end gives up first, and that is not the game's answer to the request.
        int pings = game.count("ping");
        from = Clock::now();
        CHECK(!link.request({{"type", "stuck"}}, response, error, 3000) && error == "debug_timeout");
        CHECK(since(from) < 1500 && link.connected && link.awaitingGame && link.gameBusy && link.notAnswering());
        CHECK(waitForGame(link) && link.gameCameBack && !link.gameBusy && game.count("ping") == pings + 1);
        link.gameCameBack = false;
        CHECK(!link.takeAnswer(asked, answer));
        CHECK(link.request(stats, response, error) && response.value("type", std::string()) == "stats");

        // ---- A reload_scene the game takes late: it reads the scene from then on, and is
        // not back until it has.
        slowPing = true;
        pings = game.count("ping");
        CHECK(!link.request({{"type", "reload_scene"}, {"scene", "late.json"}}, response, error, 150) && error == "debug_timeout" && link.gameBusy);
        from = Clock::now();
        while (game.count("ping") == pings && since(from) < 3000)
        {
            link.pumpAwaitGame(Clock::now());
            sleepFor(5);
        }
        link.pumpAwaitGame(Clock::now());
        CHECK(game.count("ping") == pings + 1 && link.awaitingGame && link.notAnswering() && !link.gameBusy && !link.gameCameBack);
        CHECK(link.status == "Reloading late.json" && !link.takeAnswer(asked, answer));
        CHECK(waitForGame(link) && link.gameCameBack);
        link.gameCameBack = false;

        // ---- Telling the game to read a scene again (reloadScene). One the game takes
        // late: it is told once, and reads it.
        const auto tickUntil = [&](const std::function<bool()>& until, int milliseconds = 5000) {
            const Clock::time_point began = Clock::now();
            while (!until() && since(began) < milliseconds)
            {
                link.tick();
                sleepFor(5);
            }
            return until();
        };
        int reloads = game.count("reload_scene");
        from = Clock::now();
        CHECK(link.reloadScene("late.json", 150) && since(from) < 400);
        CHECK(link.connected && link.notAnswering() && link.gameBusy && !link.reloadQueued);
        CHECK(tickUntil([&]() { return link.gameCameBack; }));
        CHECK(game.count("reload_scene") == reloads + 1 && !link.reloadQueued && link.status == "Reloading late.json");
        link.gameCameBack = false;
        slowPing = false;
        // One the game's port gives up: kept, and told again once the game answers.
        reloads = game.count("reload_scene");
        droppedAsked = 0;
        CHECK(link.reloadScene("dropped.json", 150) && link.notAnswering());
        bool kept = false;
        CHECK(tickUntil([&]() {
            kept = kept || (link.reloadQueued && link.reloadQueuedScene == "dropped.json");
            return game.count("reload_scene") == reloads + 2 && !link.awaitingGame;
        }));
        CHECK(kept && !link.reloadQueued && link.connected && link.status == "Reloading dropped.json");
        link.gameCameBack = false;
        link.takeAnswer(asked, answer);
        // One asked for while the game reads another: kept, without a wait, and told when
        // the game is back.
        slowPing = true;
        reloads = game.count("reload_scene");
        CHECK(link.reloadScene("level.json") && link.awaitingGame && !link.gameBusy && link.status == "Reloading level.json");
        from = Clock::now();
        CHECK(link.reloadScene("next.json") && since(from) < 100 && link.reloadQueued && link.reloadQueuedScene == "next.json");
        CHECK(game.count("reload_scene") == reloads + 1);
        CHECK(tickUntil([&]() { return game.count("reload_scene") == reloads + 2 && !link.awaitingGame; }));
        CHECK(!link.reloadQueued && link.status == "Reloading next.json");
        slowPing = false;
        link.gameCameBack = false;
        // One the game refuses: said, and nothing is waited for.
        CHECK(!link.reloadScene("missing.json") && link.status == "Reload scene: \"scene_not_found\"" && !link.awaitingGame && link.connected);
        // And refused when it was told from the queue: what the game said is given.
        slowPing = true;
        CHECK(link.reloadScene("level.json") && link.reloadScene("missing.json") && link.reloadQueued);
        CHECK(tickUntil([&]() { return !link.awaitingGame && !link.reloadQueued; }));
        slowPing = false;
        CHECK(link.takeAnswer(asked, answer) && asked.value("scene", std::string()) == "missing.json" && answer.value("error", std::string()) == "scene_not_found");
    }
    {
        // ---- What the panel knows of the game (RemoteDebugView), against a game that
        // answers what the panel asks.
        std::atomic<int> delay{0};
        FakeGame played;
        played.answer = [&delay](const json& request) {
            const std::string type = request.value("type", std::string());
            json said = {{"status", "ok"}, {"id", request.value("id", 0)}};
            if (type == "stats")
            {
                said["text"] = "fps 60";
                said["paused"] = false;
            }
            else if (type == "log")
            {
                said["lines"] = request.value("after", 0) == 0 ? json::array({{{"level", "info"}, {"text", "hello"}}}) : json::array();
                said["next"] = 1;
            }
            else if (type == "frame")
            {
                said["renderer"] = "vulkan";
            }
            else if (type == "replay")
            {
                said["mode"] = "idle";
            }
            else if (type == "list_nodes")
            {
                said["nodes"] = json::array(
                    {{{"scene", "level.json"}, {"path", "Root/A"}, {"index", 0}, {"name", "A"}},
                     {{"scene", "level.json"}, {"path", "Root/B"}, {"index", 0}, {"name", "B"}}});
            }
            else if (type == "behaviours")
            {
                said["behaviours"] = json::array({{{"type", "Mover"}, {"of", request.value("path", std::string("session"))}, {"fields", {{"speed", 2.0}}}}});
            }
            else if (type == "set_field")
            {
                said["fields"] = {{"speed", request.value("value", 0.0)}};
            }
            return std::vector<Step>{Step{delay.load(), said.dump() + "\n", false}};
        };
        CHECK(played.start());

        RemoteDebugView view;
        view.port = played.port();
        view.connect(1000);
        CHECK(view.connected && view.nodes.size() == 2 && view.status == "Connected to 127.0.0.1:" + std::to_string(played.port()));
        // The editor's frames: update and poll, as the panel calls them while it is shown.
        // The longest that one frame's calls took is kept.
        const Clock::time_point began = Clock::now();
        int longest = 0;
        bool held = false;
        const auto frames = [&](const std::function<bool()>& until, int milliseconds = 5000) {
            const Clock::time_point from = Clock::now();
            while (since(from) < milliseconds)
            {
                const Clock::time_point before = Clock::now();
                view.update(held);
                view.poll(since(began) / 1000.0);
                longest = std::max(longest, since(before));
                if (until())
                {
                    return true;
                }
                sleepFor(5);
            }
            return false;
        };
        const auto shown = [&]() {
            return view.stats == "fps 60" && view.runState == "Running" && view.logText == "[info] hello\n" &&
                   view.frame.value("renderer", std::string()) == "vulkan" && view.replay.value("mode", std::string()) == "idle";
        };
        // A round of what the panel shows, an answer at a time and none waited for.
        CHECK(frames(shown) && longest < 100);
        // The nodes are the last of the round: read at the connection, and now again.
        CHECK(frames([&]() { return played.count("list_nodes") >= 2; }, 2000));
        CHECK(played.count("stats") >= 1 && played.count("frame") >= 1 && played.count("replay") >= 1 && view.nodes.size() == 2);
        // And another a quarter of a second later, not before.
        const int rounds = played.count("stats");
        CHECK(frames([&]() { return played.count("stats") > rounds; }, 2000));
        CHECK(view.logText == "[info] hello\n" && view.logCursor == 1);

        // A node is selected: its behaviours come a frame or two later. Another chosen
        // before they came is the one whose behaviours are shown.
        view.selectNode(0);
        CHECK(view.selected == 0 && view.selectedPath == "Root/A" && view.behaviours.empty());
        view.update(false);
        view.selectNode(1);
        bool others = false;
        CHECK(frames([&]() {
            others = others || (!view.behaviours.empty() && view.behaviours[0].value("of", std::string()) != "Root/B");
            return view.behaviours.size() == 1;
        }));
        CHECK(!others && view.behaviours[0].value("of", std::string()) == "Root/B" && view.selected == 1);
        // A field set in the game, and the session's behaviours.
        view.behaviours[0]["fields"]["speed"] = 7.5;
        view.sendField(0, "speed");
        CHECK(played.count("set_field") == 1 && view.behaviours[0]["fields"]["speed"] == 7.5);
        view.selectSession();
        CHECK(frames([&]() { return view.behaviours.size() == 1 && view.behaviours[0].value("of", std::string()) == "session"; }));
        view.selectNode(1);
        CHECK(frames([&]() { return view.behaviours.size() == 1 && view.behaviours[0].value("of", std::string()) == "Root/B"; }));
        // While the user holds a widget the nodes are not asked for.
        CHECK(frames([&]() { return !view.awaitingGame; }));
        held = true;
        const int listed = played.count("list_nodes");
        const int logged = played.count("log");
        CHECK(frames([&]() { return played.count("log") >= logged + 2; }, 3000) && played.count("list_nodes") == listed);
        held = false;

        // ---- A game that takes longer to answer than a request waits, every time. No
        // frame of the editor is stopped for it, the panel says the game is waited for, and
        // what the game answers is still shown.
        CHECK(frames([&]() { return !view.awaitingGame; }));
        delay = 900;
        view.stats.clear();
        view.frame = json::object();
        longest = 0;
        bool waited = false;
        CHECK(frames(
            [&]() {
                waited = waited || (view.notAnswering() && view.status == "Waiting for the game to answer");
                return view.stats == "fps 60" && view.frame.value("renderer", std::string()) == "vulkan";
            },
            9000));
        CHECK(longest < 150 && waited && view.connected);
        // What the user does is not asked of a game that is not answering, and takes no
        // time: the buttons, the nodes read again (which leaves the behaviours shown), a
        // field.
        CHECK(frames([&]() { return view.notAnswering(); }, 4000));
        const int controls = played.count("pause") + played.count("reload_behaviours") + played.count("set_field") + played.count("set_node");
        const Clock::time_point from = Clock::now();
        view.sendControl("pause");
        view.reloadBehaviours();
        view.refreshNodes();
        view.sendField(0, "speed");
        view.sendNode("active", false);
        view.sendFrame("gbuffer", true);
        view.sendReplay("record");
        CHECK(since(from) < 100 && view.connected && view.behaviours.size() == 1 && view.nodes.size() == 2);
        CHECK(played.count("pause") + played.count("reload_behaviours") + played.count("set_field") + played.count("set_node") == controls);
        CHECK(played.count("set_frame") == 0 && view.status == "Waiting for the game to answer");
        // The game is quick again: the panel says it is connected, and the buttons ask.
        delay = 0;
        CHECK(frames([&]() { return !view.notAnswering() && view.status == "Connected to 127.0.0.1:" + std::to_string(played.port()); }, 4000));
        CHECK(frames([&]() { return !view.awaitingGame; }));
        view.sendControl("pause");
        CHECK(played.count("pause") == 1 && view.connected);
        CHECK(frames([&]() { return view.behaviours.size() == 1 && view.behaviours[0].value("of", std::string()) == "Root/B"; }));

        // Let go of: nothing is kept of the game.
        view.disconnect("Disconnected");
        CHECK(!view.connected && view.nodes.empty() && view.behaviours.empty() && view.selected == -1 && view.status == "Disconnected");
        view.update(false);
        view.poll(1.0e9);
        CHECK(!view.awaitingGame);
    }
    {
        // A game that takes the connection and does not answer the first question is not
        // stayed with: it is still starting.
        FakeGame starting;
        starting.answer = [](const json& request) { return std::vector<Step>{Step{1500, FakeGame::ok(request), false}}; };
        CHECK(starting.start());
        RemoteDebugLink link;
        const Clock::time_point from = Clock::now();
        CHECK(!link.connectTo(starting.port(), 1000));
        CHECK(since(from) >= 700 && since(from) < 1400);
        CHECK(!link.connected && !link.hasSocket() && !link.awaitingGame && link.status == "debug_timeout");
    }
    {
        // Nobody there.
        int port = 0;
        {
            FakeGame gone;
            CHECK(gone.start());
            port = gone.port();
        }
        RemoteDebugLink link;
        CHECK(!link.connectTo(port, 300));
        CHECK(!link.connected && link.status == "Could not connect to 127.0.0.1:" + std::to_string(port));
        CHECK(!link.connectTo(0, 300) && link.status == "Port is 1 to 65535");
    }
}

// ---- The harness itself (UiHarness): what the tests of the windows below stand on.

bool nearTo(float a, float b, float within = 1.f)
{
    return a > b - within && a < b + within;
}

// The colour of a pixel of a picture.
struct Pixel
{
    int r = 0;
    int g = 0;
    int b = 0;
};

Pixel pixelAt(const std::vector<std::uint8_t>& picture, int width, int x, int y)
{
    const std::size_t at = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)) * 4u;
    return Pixel{picture[at], picture[at + 1], picture[at + 2]};
}

void keepPicture(const UiHarness& ui, const char* name)
{
    if (!g_pictures.empty())
    {
        const std::filesystem::path file = g_pictures / (std::string(name) + ".png");
        CHECK(ui.savePicture(file));
        std::printf("picture %s\n", file.u8string().c_str());
    }
}

void testHarness()
{
    UiHarness ui(400, 300);
    bool pressed = false;
    bool ticked = false;
    char words[64] = "";
    ui.draw = [&]() {
        ImGui::SetNextWindowPos(ImVec2(20.f, 20.f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(220.f, 200.f), ImGuiCond_Always);
        ImGui::Begin("Probe");
        if (ImGui::Button("Press me##first"))
        {
            pressed = true;
        }
        ImGui::Checkbox("Tick", &ticked);
        ImGui::SetNextItemWidth(120.f);
        ImGui::InputText("Words", words, sizeof(words));
        if (ImGui::BeginChild("rows", ImVec2(0.f, 44.f), ImGuiChildFlags_Borders))
        {
            for (int row = 0; row < 20; ++row)
            {
                ImGui::Button(("Row " + std::to_string(row)).c_str());
            }
        }
        ImGui::EndChild();
        ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(180.f, 180.f), ImVec2(200.f, 200.f), IM_COL32(255, 0, 0, 255));
        ImGui::End();
    };
    ui.frames(3);

    // What a frame laid out is found by what it was drawn with.
    const UiHarness::Item* window = ui.findWindow("Probe");
    CHECK(window != nullptr);
    if (window)
    {
        CHECK(nearTo(window->min.x, 20.f) && nearTo(window->min.y, 20.f) && nearTo(window->width(), 220.f) && nearTo(window->height(), 200.f));
    }
    CHECK(ui.findWindow("No such window") == nullptr && ui.find("No such thing") == nullptr);
    const UiHarness::Item* button = ui.find("Press me", "Probe");
    CHECK(button != nullptr && button == ui.find("Press me##first") && ui.find("Press me", "Another window") == nullptr);
    CHECK(button && button->inView() && button->window == "Probe" && button->child.empty());
    // A row at the top of a child shows whole, the next is cut by the child's edge, and one
    // far down, of which nothing shows, is not found.
    const UiHarness::Item* top = ui.find("Row 0", "Probe");
    const UiHarness::Item* cut = ui.find("Row 1", "Probe");
    CHECK(top && top->inView() && top->partlyInView() && !top->child.empty());
    CHECK(cut && !cut->inView() && cut->partlyInView());
    CHECK(ui.find("Row 19", "Probe") == nullptr);
    CHECK(ui.findAll("Row 0").size() == 1 && ui.findAll("Row 19").empty());

    // The user's hand.
    CHECK(!pressed && !ticked);
    if (button)
    {
        ui.click(*button);
    }
    CHECK(pressed);
    if (const UiHarness::Item* tick = ui.find("Tick"))
    {
        ui.click(*tick);
    }
    CHECK(ticked);
    if (const UiHarness::Item* field = ui.find("Words"))
    {
        ui.click(ImVec2(field->min.x + 30.f, field->middle().y));
        ui.type(u8"a\u00F1il");
        CHECK(std::string(words) == u8"a\u00F1il");
        ui.press(ImGuiKey_Backspace);
        CHECK(std::string(words) == u8"a\u00F1i");
    }
    else
    {
        CHECK(false);
    }

    // The frame's picture: the square drawn red is red, what is behind the windows is the
    // background, and the button has its text on it.
    const std::vector<std::uint8_t> picture = ui.picture();
    CHECK(picture.size() == 400u * 300u * 4u);
    if (picture.size() == 400u * 300u * 4u && button)
    {
        const Pixel square = pixelAt(picture, 400, 190, 190);
        CHECK(square.r == 255 && square.g == 0 && square.b == 0);
        const Pixel behind = pixelAt(picture, 400, 350, 260);
        CHECK(behind.r == 26 && behind.g == 26 && behind.b == 31);
        const Pixel face = pixelAt(picture, 400, static_cast<int>(button->min.x) + 2, static_cast<int>(button->min.y) + 2);
        int lettered = 0;
        for (int y = static_cast<int>(button->min.y); y < static_cast<int>(button->max.y); ++y)
        {
            for (int x = static_cast<int>(button->min.x); x < static_cast<int>(button->max.x); ++x)
            {
                const Pixel at = pixelAt(picture, 400, x, y);
                lettered += at.r > 200 && at.g > 200 && at.b > 200 ? 1 : 0;
            }
        }
        CHECK(face.b > face.r && lettered > 20 && lettered < static_cast<int>(button->width() * button->height()) / 2);
    }
    std::error_code ec;
    const std::filesystem::path file = g_project.parent_path() / "harness.png";
    CHECK(ui.savePicture(file) && std::filesystem::file_size(file, ec) > 200u);
    keepPicture(ui, "harness");
}

// ---- The agent panel (AgentPanel), with the simulated agent of AgentTests.

template <typename Until>
bool drawUntil(UiHarness& ui, const Until& until, int milliseconds = 15000)
{
    const Clock::time_point from = Clock::now();
    for (;;)
    {
        ui.frames(1);
        if (until())
        {
            return true;
        }
        if (since(from) >= milliseconds)
        {
            return false;
        }
        sleepFor(2);
    }
}

// All of the item shows, inside the window.
bool reachable(const UiHarness::Item* item, const UiHarness::Item* window)
{
    return item && window && item->inView() && item->min.x >= window->min.x - 0.5f && item->max.x <= window->max.x + 0.5f &&
           item->min.y >= window->min.y - 0.5f && item->max.y <= window->max.y + 0.5f;
}

void testAgentPanel()
{
#ifdef _WIN32
    const std::filesystem::path agentProgram = g_self.parent_path() / "AgentTests.exe";
#else
    const std::filesystem::path agentProgram = g_self.parent_path() / "AgentTests";
#endif
    std::error_code ec;
    if (!std::filesystem::is_regular_file(agentProgram, ec))
    {
        std::printf("FAILED: the simulated agent is not beside EditorTests (%s). Build the AgentTests target.\n", agentProgram.u8string().c_str());
        ++g_failed;
        return;
    }

    UiHarness ui(1180, 820);
    AgentPanelContext context;
    context.project = g_project;
    context.editorVersion = "0.1.0";
    context.selection = "The scene scene.json is open. Selected: the node \"Player\" (Root/Level/Player).";
    context.mcpServers = [](std::string& note) {
        note = "The editor's tools are not given to this session: uv is not found.";
        return std::vector<AgentClient::McpServer>();
    };

    // The user's agents as their file has them: read and written through these two.
    AgentSettings onDisk;
    {
        AgentProfile simulated;
        simulated.name = "Simulated";
        simulated.command = agentProgram.u8string();
        simulated.arguments = {"--agent", "basic"};
        onDisk.agents.push_back(simulated);
        onDisk.chosen = "Simulated";
    }
    int saves = 0;
    float panelWidth = 470.f;
    float panelHeight = 800.f;
    AgentPanel panel;
    panel.open = true;
    // Read as the file is: what a reader takes of what was written.
    panel.load = [&]() { return agentSettingsFromJson(agentSettingsToJson(onDisk)); };
    panel.save = [&](const AgentSettings& settings) {
        onDisk = settings;
        ++saves;
    };
    ui.draw = [&]() {
        // The panel's window, where the editor would have it docked. No Agents window here:
        // a place asked for it would land on the panel's own Begin while it is closed.
        ImGui::SetNextWindowPos(ImVec2(10.f, 10.f), ImGuiCond_Always);
        ImGui::SetNextWindowSize(ImVec2(panelWidth, panelHeight), ImGuiCond_Always);
        ImGui::Begin("Agent");
        ImGui::End();
        panel.draw(context);
    };
    const auto settled = [&]() {
        const AgentClient::State state = panel.client().state();
        return state == AgentClient::State::Ready || state == AgentClient::State::Failed;
    };

    // A first message starts the agent, and the conversation is drawn.
    ui.frames(3);
    const UiHarness::Item* window = ui.findWindow("Agent");
    CHECK(window && nearTo(window->width(), panelWidth) && nearTo(window->height(), panelHeight));
    panel.submit(context, "hello");
    CHECK(drawUntil(ui, settled));
    CHECK(panel.client().state() == AgentClient::State::Ready);
    const std::size_t afterHello = panel.client().items().size();
    CHECK(afterHello >= 2);
    ui.frames(3);
    window = ui.findWindow("Agent");
    CHECK(reachable(ui.find("##prompt", "Agent"), window));
    CHECK(reachable(ui.find("Send", "Agent"), window));
    CHECK(reachable(ui.find("Tell it what is selected", "Agent"), window));
    CHECK(reachable(ui.find("Stop agent", "Agent"), window));
    keepPicture(ui, "agent-1-conversation");

    // Written in the field and sent with Enter, as the user does.
    if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
    {
        ui.click(*prompt);
        ui.type("hello");
        ui.press(ImGuiKey_Enter);
        CHECK(drawUntil(ui, [&]() { return panel.client().items().size() > afterHello && settled(); }));
        CHECK(panel.client().state() == AgentClient::State::Ready && panel.client().items().size() > afterHello);
    }

    // A '/' written in a low panel: the commands the agent offers are listed over the
    // field, and the field and what is under it stay in the window.
    panelHeight = 300.f;
    ui.frames(3);
    CHECK(panel.client().commands().size() == 1);
    if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
    {
        const float fieldTop = prompt->min.y;
        ui.click(*prompt);
        ui.type("/");
        ui.frames(2);
        window = ui.findWindow("Agent");
        const UiHarness::Item* field = ui.find("##prompt", "Agent");
        CHECK(reachable(field, window));
        CHECK(reachable(ui.find("Send", "Agent"), window));
        CHECK(reachable(ui.find("Tell it what is selected", "Agent"), window));
        // The line of the command took its room from the conversation, not from the field.
        CHECK(field && nearTo(field->min.y, fieldTop, 2.f));
        keepPicture(ui, "agent-2-slash");
        ui.press(ImGuiKey_Backspace);
    }
    else
    {
        CHECK(false);
    }
    panelHeight = 800.f;

    // What the agent asks leave for, in a panel too narrow for its three answers side by
    // side: each stays in reach, on a line of its own, and two share a line when two fit.
    panelWidth = 150.f;
    panel.submit(context, "edit");
    CHECK(drawUntil(ui, [&]() { return panel.client().permissions().size() == 1; }));
    ui.frames(4);
    {
        window = ui.findWindow("Agent");
        const UiHarness::Item* allow = ui.find("Allow", "Agent");
        const UiHarness::Item* always = ui.find("Always allow", "Agent");
        const UiHarness::Item* reject = ui.find("Reject", "Agent");
        CHECK(reachable(allow, window) && reachable(always, window) && reachable(reject, window));
        CHECK(allow && always && reject && always->min.y > allow->max.y - 1.f && reject->min.y > always->max.y - 1.f);
        keepPicture(ui, "agent-3-leave-narrow");
    }
    panelWidth = 230.f;
    ui.frames(4);
    {
        window = ui.findWindow("Agent");
        const UiHarness::Item* allow = ui.find("Allow", "Agent");
        const UiHarness::Item* always = ui.find("Always allow", "Agent");
        const UiHarness::Item* reject = ui.find("Reject", "Agent");
        CHECK(reachable(allow, window) && reachable(always, window) && reachable(reject, window));
        CHECK(allow && always && reject && nearTo(always->min.y, allow->min.y) && always->min.x > allow->max.x &&
              reject->min.y > allow->max.y - 1.f);
        keepPicture(ui, "agent-4-leave-wider");
        // And the answer is given by pressing it.
        if (allow)
        {
            ui.click(*allow);
        }
        CHECK(drawUntil(ui, [&]() { return panel.client().permissions().empty() && settled(); }));
        CHECK(panel.client().state() == AgentClient::State::Ready);
    }
    panelWidth = 470.f;

    // The Agents window. An agent another editor added to the file since it was read is
    // there when the window is opened, and a name written with blanks round it is kept
    // without them, with the chosen agent following its new name.
    {
        AgentProfile other;
        other.name = "Added elsewhere";
        other.command = "elsewhere";
        onDisk.agents.push_back(other);
    }
    const int savesBefore = saves;
    panel.openSettings();
    ui.frames(4);
    CHECK(ui.findWindow("Agents") != nullptr);
    CHECK(panel.settings().find("Added elsewhere") != nullptr && panel.settings().find("Simulated") != nullptr);
    CHECK(ui.find("Added elsewhere", "Agents") != nullptr);
    if (const UiHarness::Item* name = ui.find("Name", "Agents"))
    {
        ui.click(ImVec2(name->min.x + 20.f, name->middle().y));
        ui.press(ImGuiKey_End);
        ui.type(" two  ");
        ui.press(ImGuiKey_Tab);
        ui.frames(3);
        CHECK(saves > savesBefore);
        CHECK(onDisk.find("Simulated two") != nullptr && onDisk.find("Simulated") == nullptr && onDisk.find("Simulated two  ") == nullptr);
        CHECK(onDisk.chosen == "Simulated two" && onDisk.find("Added elsewhere") != nullptr);
        keepPicture(ui, "agents-window");
    }
    else
    {
        CHECK(false);
    }

    // An agent added empty has no command yet, and the file gives no such agent back: it
    // stays in the window all the same, through the window closed and opened again and
    // through a second one added, and is in the file once it has its command.
    const auto pick = [&](const char* label, const char* inWindow) {
        const UiHarness::Item* item = ui.find(label, inWindow);
        CHECK(item != nullptr);
        if (item)
        {
            ui.click(*item);
            ui.frames(3);
        }
    };
    pick("Add", "Agents");
    pick("Another agent...", "");
    CHECK(panel.settings().find("Agent") != nullptr && panel.settings().find("Agent")->command.empty());
    // Closed by the cross of its title and opened again: the agents are read from the file.
    if (const UiHarness::Item* agents = ui.findWindow("Agents"))
    {
        const float half = ImGui::GetFontSize() * 0.5f;
        ui.click(ImVec2(agents->max.x - ImGui::GetStyle().FramePadding.x - half, agents->min.y + ImGui::GetStyle().FramePadding.y + half));
        ui.frames(3);
    }
    CHECK(ui.findWindow("Agents") == nullptr);
    panel.openSettings();
    ui.frames(4);
    CHECK(ui.findWindow("Agents") != nullptr && panel.settings().find("Agent") != nullptr);
    CHECK(ui.find("Agent", "Agents") != nullptr);
    pick("Add", "Agents");
    pick("Another agent...", "");
    CHECK(panel.settings().find("Agent") != nullptr && panel.settings().find("Agent 2") != nullptr);
    CHECK(agentSettingsFromJson(agentSettingsToJson(onDisk)).find("Agent") == nullptr);
    if (const UiHarness::Item* first = ui.find("Agent", "Agents"))
    {
        ui.click(*first);
        ui.frames(3);
    }
    if (const UiHarness::Item* command = ui.find("Command", "Agents"))
    {
        ui.click(ImVec2(command->min.x + 20.f, command->middle().y));
        ui.type("the-agent");
        ui.press(ImGuiKey_Tab);
        ui.frames(3);
        AgentSettings read = agentSettingsFromJson(agentSettingsToJson(onDisk));
        CHECK(read.find("Agent") != nullptr && read.find("Agent")->command == "the-agent");
        CHECK(panel.settings().find("Agent 2") != nullptr && panel.settings().find("Simulated two") != nullptr &&
              panel.settings().find("Added elsewhere") != nullptr);
    }
    else
    {
        CHECK(false);
    }

    panel.shutdown();
}

int runTests(const std::vector<std::string>& arguments)
{
    // A failed check is on the screen at once, whatever happens to the run after it.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_self = selfPath(arguments[0]);
    if (arguments.size() > 2 && arguments[1] == "--pictures")
    {
        std::error_code made;
        g_pictures = std::filesystem::absolute(std::filesystem::u8path(arguments[2]), made);
        std::filesystem::create_directories(g_pictures, made);
    }
    else if (arguments.size() > 1)
    {
        std::printf("EditorTests [--pictures <folder>]\n");
        return 2;
    }
    std::error_code ec;
    g_project = std::filesystem::temp_directory_path(ec) / "mh-editor-tests" / "the project";
    std::filesystem::remove_all(g_project.parent_path(), ec);
    std::filesystem::create_directories(g_project, ec);
    g_project = std::filesystem::canonical(g_project, ec);
    if (ec || g_project.empty())
    {
        std::printf("EditorTests could not make its folder\n");
        return 1;
    }

    testMaterialUse();
    testMeshUse();
    testProjectFileMove();
    testRemoteDebugLink();
    testHarness();
    testAgentPanel();

    std::filesystem::remove_all(g_project.parent_path(), ec);
    if (g_failed > 0)
    {
        std::printf("EditorTests failed: %d of %d checks\n", g_failed, g_checked);
        return 1;
    }
    std::printf("EditorTests passed\n");
    return 0;
}

#ifdef _WIN32
std::string narrow(const wchar_t* wide)
{
    const int size = WideCharToMultiByte(CP_UTF8, 0, wide, -1, nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<std::size_t>(size > 0 ? size - 1 : 0), '\0');
    if (size > 1)
    {
        WideCharToMultiByte(CP_UTF8, 0, wide, -1, text.data(), size, nullptr, nullptr);
    }
    return text;
}
#endif
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int index = 0; index < argc; ++index)
    {
        arguments.push_back(narrow(argv[index]));
    }
    return runTests(arguments);
}
#else
int main(int argc, char** argv)
{
    return runTests(std::vector<std::string>(argv, argv + argc));
}
#endif
