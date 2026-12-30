// Tests of the editor's own pieces that need neither its window nor the engine: the search
// for who uses a material or a mesh (AssetUse), the connection to a running game (RemoteDebugLink,
// against a game played here), the agent panel (AgentPanel) drawn with no window
// (UiHarness), with the simulated agent of AgentTests on the other side, and the start
// window (ProjectStart) drawn the same way.
//
//   EditorTests                      runs them
//   EditorTests --pictures <folder>  also writes there what each window looked like

#include "AgentPanel.h"
#include "AssetUse.h"
#include "LocalPort.h"
#include "ProjectLibrary.h"
#include "NativeDialog.h"
#include "ProjectFileMove.h"
#include "ProjectStart.h"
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

// What the Mac's own panel is told to let through for each of the editor's dialogs.
void testMacFileTypes()
{
    // A scene or a UI document: the extension has four letters, which the panel would read as
    // an old file type code and grey every .json out for. It goes by its type identifier.
    CHECK(macFileTypes("*.json") == "\"public.json\"");
    // Images: those of three letters as they are, the two of four by their identifiers.
    CHECK(macFileTypes("*.png *.jpg *.jpeg *.bmp *.tga *.tif *.tiff") ==
          "\"png\", \"jpg\", \"public.jpeg\", \"bmp\", \"tga\", \"tif\", \"public.tiff\"");
    CHECK(macFileTypes("*.wav *.ogg") == "\"wav\", \"ogg\"" && macFileTypes("*.efkefc *.efkproj") == "\"efkefc\", \"efkproj\"");
    CHECK(macFileTypes("*.JSON  *.Png") == "\"public.json\", \"png\"");
    // One of four letters that has no identifier here cannot be named to the panel: the
    // dialog shows every file as one that can be chosen, and greys none out by mistake.
    CHECK(macFileTypes("*.blend *.fbx *.obj *.gltf *.glb").empty() && macFileTypes("*.mpg *.mpeg *.mp4 *.webm").empty());
    CHECK(macFileTypes("*.mpg *.mpeg *.mp4") == "\"mpg\", \"public.mpeg\", \"mp4\"");
    // Nothing to filter by, every file, and what cannot be written in the script.
    CHECK(macFileTypes("").empty() && macFileTypes("*").empty() && macFileTypes("*.*").empty() && macFileTypes("*.a\"b").empty());
}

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
        CHECK(result.ok && result.moved && result.references == 0 && result.rewritten.empty() && result.alsoMoved.empty() &&
              (result.code == std::vector<std::string>{"Behaviours/Other.cpp"}));
        CHECK(result.from == "tex/other.png" && result.to == "art/other.png");
    }

    // ---- The folders that are not the project's content, in any case of their letters; the
    // files the engine opens by a name of its own; and a name that is not text.
    {
        write("startup.txt", "scene.json");
        write("ui/pause.json", "{}");
        write("ui/fonts/default.fnt", "font");
        write("locale/en.json", "{}");
        write("art/note.txt", "note");
        CHECK(refused("art/other.png", "source/other.png") && refused("art/other.png", "BUILD/other.png") && refused("art/other.png", "behaviours/other.png"));
        CHECK(refused("SOURCE/stone.tga", "art/stone.tga") && refused("art/other.png", "art/WEB/other.png"));
        CHECK(refused("startup.txt", "begin.txt") && refused("ui/pause.json", "ui/stop.json") && refused("ui/fonts/default.fnt", "ui/fonts/plain.fnt"));
        CHECK(refused("locale/en.json", "locale/english.json") && refused("art/note.txt", "startup.txt") && refused("art/note.txt", "Startup.TXT"));
        const std::string cut = std::string("art/oth\xC3") + ".png";
        const ProjectFileMove result = moveProjectFile(root, "art/other.png", cut);
        CHECK(!result.ok && !result.moved && !result.error.empty() && !checkProjectFileMove(root, "art/other.png", cut).empty() && there("art/other.png"));
        CHECK(!moveProjectFile(root, cut, "art/x.png").moved);
    }

    // ---- A texture of a project that keeps its textures compressed: the image is no longer
    // there, only its copies, and the files name it by the image. It moves by the image's
    // name, or by the name of either copy.
    {
        write("tex/gone.png.bc7s.dds", "colour");
        write("tex/gone.png.bc7l.dds", "data");
        write("mats.json", "{\"textures\": {\"albedo\": \"tex/gone.png\"}}");
        CHECK(checkProjectFileMove(root, "tex/gone.png", "art/gone.png").empty());
        ProjectFileMove result = moveProjectFile(root, "tex/gone.png", "art/gone.png");
        CHECK(result.ok && result.moved && result.references == 1 && (result.rewritten == std::vector<std::string>{"mats.json"}));
        CHECK((result.alsoMoved == std::vector<std::string>{"art/gone.png.bc7s.dds", "art/gone.png.bc7l.dds"}) && !there("tex/gone.png.bc7s.dds"));
        CHECK(read("mats.json") == "{\"textures\": {\"albedo\": \"art/gone.png\"}}" && read("art/gone.png.bc7l.dds") == "data" && !there("art/gone.png"));
        // By the name of a copy: the image is what is renamed, and both copies go.
        result = moveProjectFile(root, "art/gone.png.bc7s.dds", "art/back.png.bc7s.dds");
        CHECK(result.ok && result.from == "art/gone.png" && result.to == "art/back.png" && result.references == 1);
        CHECK(there("art/back.png.bc7s.dds") && there("art/back.png.bc7l.dds") && !there("art/gone.png.bc7l.dds"));
        CHECK(read("mats.json") == "{\"textures\": {\"albedo\": \"art/back.png\"}}");
        // A copy keeps its ending, and no other file takes one.
        CHECK(refused("art/back.png.bc7s.dds", "art/x.png") && refused("art/back.png.bc7s.dds", "art/x.png.bc7l.dds"));
        CHECK(refused("art/missing.png", "art/there.png") && refused("art/missing.png.bc7s.dds", "art/there.png.bc7s.dds"));
    }

    // ---- A puppet is JSON under another ending: it is read for names and renamed where
    // it is. One written by hand that names its atlas from its own folder stays in it; one
    // that names it from the project's folder, as the editor writes it, goes to another.
    {
        write("puppets/face.mhpuppet", "{\"texture\": \"../art/slate.png\", \"name\": \"face\"}");
        ProjectFileMove result = moveProjectFile(root, "art/slate.png", "art/chalk.png");
        CHECK(result.ok && std::find(result.rewritten.begin(), result.rewritten.end(), "puppets/face.mhpuppet") != result.rewritten.end());
        CHECK(read("puppets/face.mhpuppet") == "{\"texture\": \"../art/chalk.png\", \"name\": \"face\"}");
        CHECK(checkProjectFileMove(root, "puppets/face.mhpuppet", "art/face.mhpuppet").find("../art/chalk.png") != std::string::npos);
        CHECK(there("puppets/face.mhpuppet"));
        result = moveProjectFile(root, "puppets/face.mhpuppet", "puppets/head.mhpuppet");
        CHECK(result.ok && there("puppets/head.mhpuppet"));
        write("puppets/hand.mhpuppet", "{\"texture\": \"art/chalk.png\"}");
        result = moveProjectFile(root, "puppets/hand.mhpuppet", "art/hand.mhpuppet");
        CHECK(result.ok && there("art/hand.mhpuppet") && !there("puppets/hand.mhpuppet"));
        CHECK(read("art/hand.mhpuppet") == "{\"texture\": \"art/chalk.png\"}");
    }

    // ---- A name is read as the engine reads it. A font named without its extension, by a
    // value whose key says it is a font; a bare file name that is found under ui/; and a
    // string that names a file of the JSON's own folder, which is not the one of the same
    // path from the project's folder.
    {
        write("ui/fonts/title.ttf", "face");
        write("ui/sheet.png", "sheet");
        write("ui/hud.json", "{\"widgets\": [{\"font\": \"fonts/title\"}], \"image\": \"sheet.png\"}");
        // The same text where no key says it is a font: some words, not a name.
        write("ui/label.json", "{\"text\": \"fonts/title\"}");
        // A UI prefab: a UI document kept in another folder.
        write("prefabs/card.json", "{\"widgets\": [], \"image\": \"sheet.png\", \"titleFont\": \"ui/fonts/title\", \"font\": \"ui/fonts/title.ttf\"}");
        // The same text as the font's name in the same file, where it names nothing: a
        // widget's own words, and a key. Only the font's place changes.
        write("ui/same.json", "{\"widgets\": [{\"font\": \"fonts/title\", \"text\": \"fonts/title\"}], \"fonts/title\": 1}");
        ProjectFileMove result = moveProjectFile(root, "ui/fonts/title.ttf", "ui/fonts/head.ttf");
        CHECK(result.ok && result.references == 4);
        CHECK(read("ui/hud.json") == "{\"widgets\": [{\"font\": \"fonts/head\"}], \"image\": \"sheet.png\"}");
        CHECK(read("ui/label.json") == "{\"text\": \"fonts/title\"}");
        CHECK(read("prefabs/card.json") == "{\"widgets\": [], \"image\": \"sheet.png\", \"titleFont\": \"ui/fonts/head\", \"font\": \"ui/fonts/head.ttf\"}");
        {
            const json same = json::parse(read("ui/same.json"), nullptr, false);
            CHECK(same["widgets"][0]["font"] == "fonts/head" && same["widgets"][0]["text"] == "fonts/title" && same.contains("fonts/title"));
        }
        // A font named without its ending is the first the engine finds: with a .ttf of
        // that name there, the name is not the .fnt's, and stays when the .fnt moves.
        write("ui/fonts/body.ttf", "face");
        write("ui/fonts/body.fnt", "pages");
        write("ui/fonts/note.fnt", "pages");
        write("ui/text.json", "{\"widgets\": [{\"font\": \"fonts/body\"}, {\"font\": \"fonts/note\"}]}");
        result = moveProjectFile(root, "ui/fonts/body.fnt", "ui/fonts/plain.fnt");
        CHECK(result.ok && result.references == 0 && read("ui/text.json") == "{\"widgets\": [{\"font\": \"fonts/body\"}, {\"font\": \"fonts/note\"}]}");
        result = moveProjectFile(root, "ui/fonts/note.fnt", "ui/fonts/small.fnt");
        CHECK(result.ok && result.references == 1 && read("ui/text.json") == "{\"widgets\": [{\"font\": \"fonts/body\"}, {\"font\": \"fonts/small\"}]}");
        result = moveProjectFile(root, "ui/fonts/body.ttf", "ui/fonts/main.ttf");
        CHECK(result.ok && result.references == 1 && read("ui/text.json") == "{\"widgets\": [{\"font\": \"fonts/main\"}, {\"font\": \"fonts/small\"}]}");
        // Under ui/ still: by its bare name, as before.
        result = moveProjectFile(root, "ui/sheet.png", "ui/atlas.png");
        CHECK(result.ok && result.references == 2);
        CHECK(json::parse(read("ui/hud.json"), nullptr, false)["image"] == "atlas.png" && json::parse(read("prefabs/card.json"), nullptr, false)["image"] == "atlas.png");
        // Out of ui/: from where each file is, or from the project's folder.
        result = moveProjectFile(root, "ui/atlas.png", "art/atlas.png");
        CHECK(result.ok && result.references == 2);
        CHECK(json::parse(read("ui/hud.json"), nullptr, false)["image"] == "../art/atlas.png" &&
              json::parse(read("prefabs/card.json"), nullptr, false)["image"] == "art/atlas.png");
        // Two files of the same path, one from the project's folder and one beside the JSON
        // files of a folder. A UI document means the one beside it; a prefab or a scene, the
        // project's, whatever is beside them; a scene's own document is beside the scene.
        write("tex/own.png", "the project's");
        write("levels/tex/own.png", "the level's");
        write("levels/four.json", "{\"widgets\": [], \"image\": \"tex/own.png\"}");
        write("levels/six.json", "{\"nodes\": [{\"texture\": \"tex/own.png\"}], \"document\": \"tex/own.png\"}");
        write("five.json", "{\"image\": \"tex/own.png\"}");
        result = moveProjectFile(root, "tex/own.png", "tex/theirs.png");
        CHECK(result.ok && result.references == 2 && (result.rewritten == std::vector<std::string>{"five.json", "levels/six.json"}));
        CHECK(read("levels/four.json") == "{\"widgets\": [], \"image\": \"tex/own.png\"}" && read("five.json") == "{\"image\": \"tex/theirs.png\"}" && there("levels/tex/own.png"));
        // (The same text in two places, one of them changed: the file is written again whole.)
        {
            const json six = json::parse(read("levels/six.json"), nullptr, false);
            CHECK(six["nodes"][0]["texture"] == "tex/theirs.png" && six["document"] == "tex/own.png");
        }
        result = moveProjectFile(root, "levels/tex/own.png", "levels/tex/level.png");
        CHECK(result.ok && result.references == 2);
        CHECK(read("levels/four.json") == "{\"widgets\": [], \"image\": \"tex/level.png\"}");
        {
            const json six = json::parse(read("levels/six.json"), nullptr, false);
            CHECK(six["nodes"][0]["texture"] == "tex/theirs.png" && six["document"] == "tex/level.png");
        }
    }

    // ---- A texture named by its compressed copy is named by the copy's new name; a place
    // where another texture's copies are is taken, whether or not the image has its own; a
    // folder named web below the project's top is content like any other; and a name the
    // system would read as another is no name.
    {
        write("art/web/tile.png", "tile");
        write("art/web/tile.png.bc7s.dds", "small");
        write("art/web/uses.json", "{\"image\": \"art/web/tile.png\", \"copy\": \"art/web/tile.png.bc7s.dds\"}");
        ProjectFileMove result = moveProjectFile(root, "art/web/tile.png", "art/web/slab.png");
        CHECK(result.ok && result.references == 2 && there("art/web/slab.png") && there("art/web/slab.png.bc7s.dds"));
        CHECK(read("art/web/uses.json") == "{\"image\": \"art/web/slab.png\", \"copy\": \"art/web/slab.png.bc7s.dds\"}");
        CHECK(refused("Web/index.html", "art/index.html") && refused("web/a.png", "art/a.png") && refused("art/web/slab.png", "WEB/slab.png"));
        // Only its copies are there of "ghost": no image goes under that name.
        write("art/ghost.png.bc7l.dds", "large");
        write("art/plain.png", "plain");
        CHECK(refused("art/plain.png", "art/ghost.png") && there("art/plain.png"));
        CHECK(refused("art/plain.png", "art/plain2.png.") && refused("art/plain.png", "art/plain2.png ") && refused("art/plain.png.", "art/plain2.png"));
        CHECK(refused("art./plain.png", "art/plain2.png") && there("art/plain.png"));
    }

#ifdef _WIN32
    // ---- A JSON file of the project that cannot be read now may name the file: nothing is
    // moved. And one that cannot be written again: the file has moved, that JSON is whole and
    // still has the old name, nothing is left beside it, and the answer says so.
    {
        write("held.json", "{\"image\": \"art/other.png\"}");
        const fs::path held = root / "held.json";
        const HANDLE lock = CreateFileW(held.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        CHECK(lock != INVALID_HANDLE_VALUE);
        ProjectFileMove result = moveProjectFile(root, "art/other.png", "art/another.png");
        CHECK(!result.ok && !result.moved && result.error.find("held.json") != std::string::npos && there("art/other.png") && !there("art/another.png"));
        if (lock != INVALID_HANDLE_VALUE)
        {
            CloseHandle(lock);
        }
        // One that cannot be written again: the move is taken back, and all is as it was.
        write("holds.json", "{\"image\": \"art/other.png\"}");
        fs::permissions(held, fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write, fs::perm_options::remove, ec);
        result = moveProjectFile(root, "art/other.png", "art/another.png");
        CHECK(!result.ok && !result.moved && result.error.find("held.json") != std::string::npos && there("art/other.png") && !there("art/another.png"));
        CHECK(result.rewritten.empty() && result.alsoMoved.empty() && result.references == 0);
        CHECK(read("held.json") == "{\"image\": \"art/other.png\"}" && !there("held.json.moving"));
        CHECK(read("holds.json") == "{\"image\": \"art/other.png\"}" && !there("holds.json.moving"));
        fs::permissions(held, fs::perms::owner_write, fs::perm_options::add, ec);
        // A file that goes with it and does not move: the file is taken back too.
        write("art/other.png.bc7s.dds", "small");
        {
            const fs::path copy = root / "art" / "other.png.bc7s.dds";
            const HANDLE kept = CreateFileW(copy.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            CHECK(kept != INVALID_HANDLE_VALUE);
            result = moveProjectFile(root, "art/other.png", "art/another.png");
            CHECK(!result.ok && !result.moved && result.error.find("other.png.bc7s.dds") != std::string::npos);
            CHECK(there("art/other.png") && there("art/other.png.bc7s.dds") && !there("art/another.png"));
            CHECK(read("held.json") == "{\"image\": \"art/other.png\"}" && !there("held.json.moving") && !there("holds.json.moving"));
            if (kept != INVALID_HANDLE_VALUE)
            {
                CloseHandle(kept);
            }
        }
        // Let go of, it all goes.
        result = moveProjectFile(root, "art/other.png", "art/another.png");
        CHECK(result.ok && result.moved && result.references == 2 && there("art/another.png") && there("art/another.png.bc7s.dds"));
        CHECK(read("held.json") == "{\"image\": \"art/another.png\"}" && read("holds.json") == "{\"image\": \"art/another.png\"}");
    }
#endif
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
        // Told twice: the queue it waited in between may be filled and emptied in one tick.
        CHECK(tickUntil([&]() { return game.count("reload_scene") == reloads + 2 && !link.awaitingGame; }));
        CHECK(droppedAsked == 2 && !link.reloadQueued && link.connected && link.status == "Reloading dropped.json");
        link.gameCameBack = false;
        link.takeAnswer(asked, answer);
        // One the game's port gives up while a later one waits to be told: the later one is
        // of a scene saved since, and it is the one the game reads.
        reloads = game.count("reload_scene");
        droppedAsked = 0;
        CHECK(link.reloadScene("dropped.json", 150) && link.notAnswering());
        CHECK(link.reloadScene("newer.json") && link.reloadQueued && link.reloadQueuedScene == "newer.json");
        CHECK(tickUntil([&]() { return game.count("reload_scene") == reloads + 2 && !link.awaitingGame; }));
        CHECK(!link.reloadQueued && link.connected && link.status == "Reloading newer.json" && droppedAsked == 1);
        link.gameCameBack = false;
        link.takeAnswer(asked, answer);
        // A request made with no time left, when the answer to a posted one has come and is
        // not read yet: that answer is read, the request is sent all the same, and the
        // connection is not closed for it.
        CHECK(link.post(stats));
        sleepFor(150);
        CHECK(!link.request({{"type", "frame"}}, response, error, 0) && error == "debug_timeout" && link.connected && link.awaitingGame);
        CHECK(link.takeAnswer(asked, answer) && asked == stats);
        CHECK(waitForGame(link));
        CHECK(link.takeAnswer(asked, answer) && asked.value("type", std::string()) == "frame" && answer.value("type", std::string()) == "frame");
        link.gameCameBack = false;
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
        // A reload that still waits is of a scene saved before the one asked for now, which
        // the game takes at once: the earlier one is not told after it.
        reloads = game.count("reload_scene");
        link.reloadQueued = true;
        link.reloadQueuedScene = "older.json";
        CHECK(link.reloadScene("level.json") && !link.reloadQueued && link.reloadQueuedScene.empty());
        CHECK(tickUntil([&]() { return !link.awaitingGame; }));
        for (int i = 0; i < 5; ++i)
        {
            link.tick();
            sleepFor(20);
        }
        CHECK(game.count("reload_scene") == reloads + 1 && link.status == "Reloading level.json");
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

// What a word of the conversation names, for a click that opens it.
void testAgentPathNamed()
{
    namespace fs = std::filesystem;
    const fs::path project = g_project / "named";
    std::error_code ec;
    fs::create_directories(project / "src" / "deep folder", ec);
    {
        std::ofstream(project / "src" / "main.cpp") << "int main() {}";
        std::ofstream(project / "scene.json") << "{}";
        std::ofstream(project / "src" / "deep folder" / "a b.txt") << "x";
    }
    const auto named = [&](const char* word) { return agentPathNamed(word, project); };
    const fs::path main = (project / "src" / "main.cpp").lexically_normal();
    // From the project's folder, with either slash, and from a disk's root.
    CHECK(named("src/main.cpp") == main && named("src\\main.cpp") == main && named(main.u8string().c_str()) == main);
    CHECK(named("scene.json") == (project / "scene.json").lexically_normal() && named("src/") == (project / "src").lexically_normal());
    // The marks round it, a line after it, a link of Markdown, an address of a file.
    CHECK(named("`src/main.cpp`,") == main && named("(src/main.cpp)") == main && named("\"src/main.cpp\".") == main && named("**src/main.cpp**") == main);
    CHECK(named("src/main.cpp:42") == main && named("src/main.cpp:42:7") == main && named("src/main.cpp#L42") == main && named("src/main.cpp(42)") == main);
    CHECK(named("[the source](src/main.cpp)") == main && named("[main.cpp](src/main.cpp):") == main);
    {
        std::string address = "file:///" + (project / "src" / "deep folder" / "a b.txt").generic_u8string();
        for (std::size_t at = address.find(' '); at != std::string::npos; at = address.find(' '))
        {
            address.replace(at, 1, "%20");
        }
        CHECK(agentPathNamed(address, project) == (project / "src" / "deep folder" / "a b.txt").lexically_normal());
    }
    // What is not there, what is no path, an address of another kind, and a name with no project to look in.
    CHECK(named("src/other.cpp").empty() && named("main").empty() && named("src").empty() && named("").empty() && named(".").empty());
    CHECK(named("https://example.com/src/main.cpp").empty() && named("12:30").empty() && named("...").empty());
    CHECK(agentPathNamed("src/main.cpp", fs::path()).empty() && agentPathNamed(std::string("src/ma\xC3"), project).empty());

    // What is said of a file that goes with a message. A picture goes whole only when it
    // fits and the agent that runs takes pictures; with no agent running that is not known.
    {
        const auto says = [](bool picture, bool fits, bool known, bool takes, const char* part) {
            return std::string(agentFileHint(picture, fits, known, takes)).find(part) != std::string::npos;
        };
        CHECK(says(true, true, true, true, "as a picture.") && !says(true, true, true, true, "link"));
        CHECK(says(true, true, true, false, "takes no pictures") && says(true, true, true, false, "link"));
        CHECK(says(true, false, true, true, "Too large") && says(true, false, false, false, "Too large"));
        CHECK(says(true, true, false, true, "to any other") && says(true, true, false, false, "to any other"));
        CHECK(says(false, true, true, true, "as a link") && !says(false, true, true, true, "picture"));
    }

    // A name of another machine is none: asking whether it is there would reach out to it.
    // (This machine by its number, so that nothing leaves it if the check ever fails.)
    CHECK(named("//127.0.0.1/share/a.txt").empty() && named("\\\\127.0.0.1\\share\\a.txt").empty());
    CHECK(named("file:////127.0.0.1/share/a.txt").empty() && named("/\\127.0.0.1/share/a.txt").empty());
    // A file that is there, named the way that begins as such a name does.
#ifdef _WIN32
    CHECK(named(("\\\\?\\" + (project / "src" / "main.cpp").u8string()).c_str()).empty());
#else
    CHECK(named(("/" + (project / "src" / "main.cpp").u8string()).c_str()).empty());
#endif
    // Nor is one with a byte that is no letter: the "%00" of an address would end the name
    // early for the system, after it was judged by all of it.
    {
        const std::string address = "file:///" + (project / "src" / "main.cpp").generic_u8string();
        CHECK(agentPathNamed(address, project) == (project / "src" / "main.cpp").lexically_normal());
        CHECK(agentPathNamed(address + "%00.txt", project).empty() && agentPathNamed(address + "%0A", project).empty());
        CHECK(agentPathNamed(std::string("src/main.cpp\x01"), project).empty());
    }

    // The marks of bold go from a paragraph, and nothing else that is two stars: not those
    // of a span of code, nor those of a name, nor a mark with no pair.
    {
        const auto shown = [](const std::string& text) {
            std::string out;
            return agentBoldMarksOut(text.data(), text.data() + text.size(), out) ? out : text;
        };
        CHECK(shown("a **bold** word") == "a bold word" && shown("**a** and **b**") == "a and b");
        CHECK(shown("src/**/*.cpp") == "src/**/*.cpp" && shown("a/**/b and c/**/d") == "a/**/b and c/**/d");
        CHECK(shown("`**kept**` and **gone**") == "`**kept**` and gone");
        CHECK(shown("2 ** 3 ** 4") == "2 ** 3 ** 4" && shown("**") == "**" && shown("****") == "****" && shown("**open only") == "**open only");
        const std::string plain = "plain";
        std::string untouched = "as it was";
        CHECK(!agentBoldMarksOut(plain.data(), plain.data() + plain.size(), untouched) && untouched == "as it was");
    }

    // A picture as Windows keeps one in its clipboard, made red, green, blue and how much
    // shows. Its fourth byte counts only in a picture that uses it.
    {
        std::vector<std::uint8_t> rgba;
        // Taken of the screen: the fourth byte is nothing, and the picture shows whole.
        const std::uint8_t screen[8] = {10, 20, 30, 0, 40, 50, 60, 0};
        clipboardRowsToRgba(screen, 2, 1, 8, 4, true, rgba);
        CHECK(rgba == std::vector<std::uint8_t>({30, 20, 10, 255, 60, 50, 40, 255}));
        // The byte left at anything: a colour is above it somewhere, so it is not how much shows.
        const std::uint8_t noise[8] = {10, 20, 30, 0, 40, 50, 60, 200};
        clipboardRowsToRgba(noise, 2, 1, 8, 4, true, rgba);
        CHECK(rgba == std::vector<std::uint8_t>({30, 20, 10, 255, 60, 50, 40, 255}));
        // A see-through picture: red that half shows, its colour given back whole, and a
        // pixel of which nothing shows.
        const std::uint8_t through[8] = {0, 0, 128, 128, 0, 0, 0, 0};
        clipboardRowsToRgba(through, 2, 1, 8, 4, true, rgba);
        CHECK(rgba == std::vector<std::uint8_t>({255, 0, 0, 128, 0, 0, 0, 0}));
        // Three bytes a pixel, rows of eight bytes, the last row first.
        const std::uint8_t upward[16] = {1, 2, 3, 4, 5, 6, 0, 0, 7, 8, 9, 10, 11, 12, 0, 0};
        clipboardRowsToRgba(upward, 2, 2, 8, 3, false, rgba);
        CHECK(rgba == std::vector<std::uint8_t>({9, 8, 7, 255, 12, 11, 10, 255, 3, 2, 1, 255, 6, 5, 4, 255}));
    }
    fs::remove_all(project, ec);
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
        // As the plain one, and it brings a session back when asked to.
        simulated.arguments = {"--agent", "keeps"};
        onDisk.agents.push_back(simulated);
        onDisk.chosen = "Simulated";
    }
    int saves = 0;
    float panelWidth = 470.f;
    float panelHeight = 800.f;
    // What the panel keeps beside the agents, as its file has it.
    AgentPanelKept keptOnDisk;
    const auto keptFor = [&](AgentPanel& one) {
        one.loadKept = [&]() { return agentPanelKeptFromJson(agentPanelKeptToJson(keptOnDisk)); };
        one.saveKept = [&](const AgentPanelKept& kept) { keptOnDisk = kept; };
    };
    AgentPanel panel;
    panel.open = true;
    // Read as the file is: what a reader takes of what was written.
    panel.load = [&]() { return agentSettingsFromJson(agentSettingsToJson(onDisk)); };
    panel.save = [&](const AgentSettings& settings) {
        onDisk = settings;
        ++saves;
    };
    keptFor(panel);
    AgentPanel* shown = &panel;
    ui.draw = [&]() {
        // The panel's window, where the editor would have it docked. No Agents window here:
        // a place asked for it would land on the panel's own Begin while it is closed.
        if (shown->open)
        {
            ImGui::SetNextWindowPos(ImVec2(10.f, 10.f), ImGuiCond_Always);
            ImGui::SetNextWindowSize(ImVec2(panelWidth, panelHeight), ImGuiCond_Always);
            ImGui::Begin("Agent");
            ImGui::End();
        }
        shown->draw(context);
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
    // Kept for the next run of the editor: that the panel is shown, and this conversation,
    // by the user's first words in it, as the last of this agent in this project.
    CHECK(keptOnDisk.open && keptOnDisk.sessions.size() == 1);
    if (keptOnDisk.sessions.size() == 1)
    {
        const AgentKeptSession& last = keptOnDisk.sessions[0];
        CHECK(last.agent == "Simulated" && last.sessionId == "sess_1" && last.title == "hello" &&
              last.project == g_project.lexically_normal().generic_u8string());
    }
    // The field and the button beside it have round corners: at a corner of each the
    // window shows through, and a little way in it is the field, or the button.
    {
        const std::vector<std::uint8_t> picture = ui.picture();
        const Pixel ground = pixelAt(picture, ui.width(), static_cast<int>(window->min.x) + 4, static_cast<int>(window->max.y) - 30);
        for (const char* label : {"##prompt", "Send"})
        {
            const UiHarness::Item* item = ui.find(label, "Agent");
            CHECK(item != nullptr);
            if (item)
            {
                const Pixel corner = pixelAt(picture, ui.width(), static_cast<int>(item->min.x), static_cast<int>(item->min.y));
                const Pixel inside = pixelAt(picture, ui.width(), static_cast<int>(item->min.x) + 9, static_cast<int>(item->min.y) + 9);
                CHECK(corner.r == ground.r && corner.g == ground.g && corner.b == ground.b);
                CHECK(inside.r != ground.r || inside.g != ground.g || inside.b != ground.b);
            }
        }
    }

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

    // What the agent wrote last, and the run of text it is drawn as: the last of the window.
    const auto lastAgentText = [&]() {
        const std::vector<AgentClient::Item>& items = panel.client().items();
        for (auto it = items.rbegin(); it != items.rend(); ++it)
        {
            if (it->kind == AgentClient::Item::Kind::Agent)
            {
                return it->text;
            }
        }
        return std::string();
    };
    const auto runs = [&]() { return ui.findAll("##text", "Agent"); };
    const auto answered = [&](const std::string& words) {
        return drawUntil(ui, [&]() { return settled() && lastAgentText() == words; });
    };
    const auto write = [&](const char* words) {
        ui.type(words);
    };

    // ---- Enter sends. With Shift or Ctrl it begins a new line; and on a Mac, where the
    // interface has Ctrl and the system's key the other way round, with either of those two.
    if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
    {
        ui.click(*prompt);
        write("one");
        ui.press(ImGuiKey_Enter, ImGuiMod_Shift);
        CHECK(panel.written() == "one\n" && panel.client().state() == AgentClient::State::Ready);
        write("two");
        ui.press(ImGuiKey_Enter);
        CHECK(answered("echo: one\ntwo") && panel.written().empty());
        write("a");
        ui.press(ImGuiKey_Enter, ImGuiMod_Ctrl);
        write("b");
        CHECK(panel.written() == "a\nb");
        ui.press(ImGuiKey_Enter);
        CHECK(answered("echo: a\nb"));
        ui.asMac(true);
        write("c");
        ui.press(ImGuiKey_Enter, ImGuiMod_Ctrl);
        write("d");
        ui.press(ImGuiKey_Enter, ImGuiMod_Super);
        write("e");
        CHECK(panel.written() == "c\nd\ne");
        ui.press(ImGuiKey_Enter);
        CHECK(answered("echo: c\nd\ne"));
        ui.asMac(false);
    }
    else
    {
        CHECK(false);
    }

    // ---- The conversation's text is selected with the pointer and copied.
    panel.submit(context, "alpha beta");
    CHECK(answered("echo: alpha beta"));
    ui.frames(3);
    {
        const std::vector<const UiHarness::Item*> all = runs();
        CHECK(all.size() >= 2);
        if (all.size() >= 2)
        {
            const UiHarness::Item answer = *all.back();
            const UiHarness::Item asked = *all[all.size() - 2];
            const float y = answer.middle().y;
            const auto across = [](const char* words) { return ImGui::CalcTextSize(words).x; };
            // All of the answer, from its first letter to after its last.
            ui.drag(ImVec2(answer.min.x + 1.f, y), ImVec2(answer.min.x + across("echo: alpha beta") + 3.f, y));
            CHECK(panel.selectedText() == "echo: alpha beta");
            keepPicture(ui, "agent-5-selected");
            // A part of it, and backwards.
            ui.drag(ImVec2(answer.min.x + across("echo: ") + 1.f, y), ImVec2(answer.min.x + across("echo: alpha") + 1.f, y));
            CHECK(panel.selectedText() == "alpha");
            ui.drag(ImVec2(answer.min.x + across("echo: alpha") + 1.f, y), ImVec2(answer.min.x + across("echo: ") + 1.f, y));
            CHECK(panel.selectedText() == "alpha");
            // From the user's words to the agent's: two pieces of the conversation, with a line between them.
            ui.drag(ImVec2(asked.min.x + 1.f, asked.middle().y), ImVec2(answer.min.x + across("echo: alpha beta") + 3.f, y));
            CHECK(panel.selectedText() == "alpha beta\n\necho: alpha beta");
            // A word, by pressing twice on it; and Copy takes it.
            ui.doubleClick(ImVec2(answer.min.x + across("echo: alpha b") + 1.f, y));
            CHECK(panel.selectedText() == "beta");
            ui.press(ImGuiKey_C, ImGuiMod_Ctrl);
            ui.frames(2);
            CHECK(ui.clipboard() == "beta");
            // What is selected and no longer on the window is copied all the same: in a
            // panel made low, only the end of the conversation shows, and a Copy draws what
            // it takes.
            ui.doubleClick(ImVec2(asked.min.x + across("al") + 1.f, asked.middle().y));
            CHECK(panel.selectedText() == "alpha");
            const float tall = panelHeight;
            panelHeight = 150.f;
            ui.frames(3);
            CHECK(panel.selectedText().empty() && panel.wantsCopyKey());
            ui.press(ImGuiKey_C, ImGuiMod_Ctrl);
            ui.frames(3);
            CHECK(ui.clipboard() == "alpha");
            panelHeight = tall;
            ui.frames(3);
            CHECK(panel.selectedText() == "alpha");
            // One press on the text: nothing is selected any more. And Escape lets go of what is.
            ui.click(ImVec2(answer.min.x + across("echo: al") + 1.f, y));
            CHECK(panel.selectedText().empty());
            ui.doubleClick(ImVec2(answer.min.x + across("echo: alpha b") + 1.f, y));
            CHECK(panel.selectedText() == "beta");
            ui.press(ImGuiKey_Escape);
            CHECK(panel.selectedText().empty());
            // And the field takes what is written after all of it.
            if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
            {
                ui.click(*prompt);
                write("x");
                CHECK(panel.written() == "x");
                ui.press(ImGuiKey_Backspace);
            }
        }
    }

    // ---- A file the conversation names is opened by a click on its name with Ctrl held.
    {
        std::error_code made;
        std::filesystem::create_directories(g_project / "notes", made);
        std::ofstream(g_project / "notes" / "readme.md") << "read me";
        std::vector<std::filesystem::path> opened;
        context.openPath = [&](const std::filesystem::path& path) { opened.push_back(path); };
        panel.submit(context, "see notes/readme.md and nothing.txt now");
        CHECK(answered("echo: see notes/readme.md and nothing.txt now"));
        ui.frames(3);
        const std::vector<const UiHarness::Item*> all = runs();
        CHECK(!all.empty());
        if (!all.empty())
        {
            const UiHarness::Item answer = *all.back();
            const float y = answer.middle().y;
            const ImVec2 onName(answer.min.x + ImGui::CalcTextSize("echo: see notes/re").x, y);
            const ImVec2 onNothing(answer.min.x + ImGui::CalcTextSize("echo: see notes/readme.md and noth").x, y);
            // Without the key it is text as any other.
            ui.click(onName);
            CHECK(opened.empty());
            ui.click(onName, ImGuiMod_Ctrl);
            CHECK(opened.size() == 1 && opened[0] == (g_project / "notes" / "readme.md").lexically_normal() && panel.selectedText().empty());
            // A name of nothing that is there opens nothing.
            ui.click(onNothing, ImGuiMod_Ctrl);
            CHECK(opened.size() == 1);
            // On a Mac the key is the system's own.
            ui.asMac(true);
            ui.click(onName, ImGuiMod_Super);
            CHECK(opened.size() == 2);
            ui.asMac(false);
        }
        context.openPath = nullptr;
    }

    // ---- Files go with a message: let go of over the window, or chosen with the button.
    {
        const std::filesystem::path shot = g_project / "shot one.png";
        const std::filesystem::path notes = g_project / "notes" / "readme.md";
        {
            std::ofstream out(shot, std::ios::binary);
            out << "\x89PNG-not a real picture";
        }
        window = ui.findWindow("Agent");
        const ImVec2 over = window ? window->middle() : ImVec2(100.f, 100.f);
        const auto letGo = [&](const std::filesystem::path& file, const ImVec2& where) {
            context.droppedFiles = {file};
            context.dropX = where.x;
            context.dropY = where.y;
            ui.frames(1);
            context.droppedFiles.clear();
            ui.frames(2);
        };
        // Not over the panel: not its file. A folder is none either.
        letGo(shot, ImVec2(900.f, 400.f));
        CHECK(panel.attached().empty());
        letGo(g_project, over);
        CHECK(panel.attached().empty());
        letGo(shot, over);
        CHECK(panel.attached().size() == 1 && panel.attached()[0].file == shot);
        // The same again is the same file once.
        letGo(shot, over);
        CHECK(panel.attached().size() == 1);
        // With the pointer on its name, the picture is shown. (Here a picture that is not
        // the interface's own font is drawn as a white rectangle: 120 by 60 of it.)
        {
            const auto white = [&]() {
                const std::vector<std::uint8_t> picture = ui.picture();
                int count = 0;
                for (std::size_t at = 0; at + 3 < picture.size(); at += 4)
                {
                    count += picture[at] == 255 && picture[at + 1] == 255 && picture[at + 2] == 255 ? 1 : 0;
                }
                return count;
            };
            int asked = 0;
            context.picture = [&](const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height) {
                ++asked;
                texture = 99;
                width = 120;
                height = 60;
                return file == shot;
            };
            const UiHarness::Item* cross = ui.find("x##file", "Agent");
            CHECK(cross != nullptr);
            if (cross)
            {
                ui.moveMouse(ImVec2(10.f, 700.f));
                const int before = white();
                ui.moveMouse(ImVec2(cross->max.x + 14.f, cross->middle().y));
                ui.frames(2);
                CHECK(asked > 0 && white() - before > 120 * 60 * 9 / 10);
                keepPicture(ui, "agent-6-picture-hint");
                ui.moveMouse(ImVec2(10.f, 700.f));
            }
            context.picture = nullptr;
        }
        // A picture the clipboard holds is pasted into the field as a file of the message.
        // A text there is pasted as text, as the field does by itself.
        {
            const std::filesystem::path pasted = g_project / "pasted picture.png";
            int pastes = 0;
            context.pastePicture = [&](std::filesystem::path& file) {
                ++pastes;
                std::ofstream out(pasted, std::ios::binary);
                out << "\x89PNG-pasted";
                file = pasted;
                return true;
            };
            if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
            {
                ui.click(*prompt);
                ImGui::SetClipboardText("some words");
                ui.press(ImGuiKey_V, ImGuiMod_Ctrl);
                CHECK(panel.written() == "some words" && pastes == 0 && panel.attached().size() == 1);
                ImGui::SetClipboardText("");
                ui.press(ImGuiKey_V, ImGuiMod_Ctrl);
                CHECK(pastes == 1 && panel.attached().size() == 2 && panel.attached()[1].file == pasted && panel.written() == "some words");
                // Taken out again, and the field emptied, for what follows.
                const std::vector<const UiHarness::Item*> crosses = ui.findAll("x##file", "Agent");
                if (crosses.size() == 2)
                {
                    ui.click(*crosses[1]);
                }
                if (const UiHarness::Item* field = ui.find("##prompt", "Agent"))
                {
                    ui.click(*field);
                    ui.press(ImGuiKey_A, ImGuiMod_Ctrl);
                    ui.press(ImGuiKey_Delete);
                }
                CHECK(panel.attached().size() == 1 && panel.written().empty());
            }
            context.pastePicture = nullptr;
        }
        // The button asks for one.
        CHECK(ui.find("+##attach", "Agent") == nullptr);
        context.pickFile = [&](std::filesystem::path& file) {
            file = notes;
            return true;
        };
        ui.frames(2);
        if (const UiHarness::Item* add = ui.find("+##attach", "Agent"))
        {
            ui.click(*add);
            CHECK(panel.attached().size() == 2);
        }
        else
        {
            CHECK(false);
        }
        window = ui.findWindow("Agent");
        CHECK(reachable(ui.find("##prompt", "Agent"), window) && reachable(ui.find("Send", "Agent"), window) &&
              reachable(ui.find("Tell it what is selected", "Agent"), window));
        CHECK(ui.findAll("x##file", "Agent").size() == 2);
        keepPicture(ui, "agent-6-files");
        // One is taken out by its cross.
        if (const UiHarness::Item* cross = ui.find("x##file", "Agent"))
        {
            ui.click(*cross);
            CHECK(panel.attached().size() == 1 && panel.attached()[0].file == notes);
        }
        letGo(shot, over);
        CHECK(panel.attached().size() == 2);
        // Sent with the words. This agent takes no pictures: each goes as a link to its file.
        if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
        {
            ui.click(*prompt);
            write("files");
            ui.press(ImGuiKey_Enter);
            CHECK(drawUntil(ui, [&]() { return settled() && lastAgentText().find("pieces [link") != std::string::npos; }));
            CHECK(lastAgentText().find("[link readme.md - file:///") != std::string::npos &&
                  lastAgentText().find("[link shot one.png image/png file:///") != std::string::npos);
            CHECK(panel.attached().empty() && panel.written().empty());
            const std::vector<AgentClient::Item>& items = panel.client().items();
            bool told = false;
            for (const AgentClient::Item& item : items)
            {
                told = told || (item.kind == AgentClient::Item::Kind::User && item.text == "files" &&
                                item.attached == std::vector<std::string>{"readme.md", "shot one.png"});
            }
            CHECK(told);
            ui.frames(3);
            // The picture that went with the words is shown in the message, whole, in a
            // square of its own; the other file is a name. (Here a picture is drawn as a
            // white rectangle: one of 120 by 60 fits its square as 72 by 36.)
            {
                const auto white = [&]() {
                    const std::vector<std::uint8_t> picture = ui.picture();
                    int count = 0;
                    for (std::size_t at = 0; at + 3 < picture.size(); at += 4)
                    {
                        count += picture[at] == 255 && picture[at + 1] == 255 && picture[at + 2] == 255 ? 1 : 0;
                    }
                    return count;
                };
                for (const AgentClient::Item& item : items)
                {
                    if (item.kind == AgentClient::Item::Kind::User && item.text == "files")
                    {
                        CHECK(item.attachedFiles.size() == 2 && item.attachedFiles[1] == shot);
                    }
                }
                const int before = white();
                int asked = 0;
                context.picture = [&](const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height) {
                    ++asked;
                    texture = 99;
                    width = 120;
                    height = 60;
                    return file == shot;
                };
                ui.frames(3);
                CHECK(asked > 0 && white() - before > 72 * 36 * 9 / 10 && white() - before < 72 * 36 * 11 / 10);
                keepPicture(ui, "agent-7-files-sent");
                context.picture = nullptr;
                ui.frames(2);
                CHECK(std::abs(white() - before) < 72 * 36 / 10);
            }
        }
        context.pickFile = nullptr;
    }

    // ---- While the agent answers, what is sent waits in a queue and goes when the turn ends.
    if (const UiHarness::Item* prompt = ui.find("##prompt", "Agent"))
    {
        ui.click(*prompt);
        write("wait");
        ui.press(ImGuiKey_Enter);
        CHECK(drawUntil(ui, [&]() { return panel.client().state() == AgentClient::State::Working; }));
        ui.frames(3);
        window = ui.findWindow("Agent");
        CHECK(reachable(ui.find("Queue", "Agent"), window) && reachable(ui.find("Stop", "Agent"), window) && ui.find("Send", "Agent") == nullptr);
        CHECK(panel.queued() == 0);
        write("first in line");
        ui.press(ImGuiKey_Enter);
        CHECK(panel.queued() == 1 && panel.written().empty() && panel.client().state() == AgentClient::State::Working);
        write("to take out");
        if (const UiHarness::Item* queue = ui.find("Queue", "Agent"))
        {
            ui.click(*queue);
            // The field has the keys again a frame after the button is let go.
            ui.frames(2);
        }
        CHECK(panel.queued() == 2);
        write("second in line");
        ui.press(ImGuiKey_Enter);
        CHECK(panel.queued() == 3);
        ui.frames(2);
        window = ui.findWindow("Agent");
        CHECK(reachable(ui.find("##prompt", "Agent"), window) && reachable(ui.find("Tell it what is selected", "Agent"), window));
        CHECK(ui.findAll("x##queued", "Agent").size() == 3);
        keepPicture(ui, "agent-8-queue");
        // The second is taken out by its cross.
        {
            const std::vector<const UiHarness::Item*> crosses = ui.findAll("x##queued", "Agent");
            if (crosses.size() == 3)
            {
                ui.click(*crosses[1]);
            }
            CHECK(panel.queued() == 2);
        }
        // The turn is stopped: the first of the queue goes, and when that turn ends the next.
        const std::size_t before = panel.client().items().size();
        if (const UiHarness::Item* stop = ui.find("Stop", "Agent"))
        {
            ui.click(*stop);
        }
        CHECK(drawUntil(ui, [&]() { return panel.queued() == 0 && settled() && lastAgentText() == "echo: second in line"; }));
        {
            std::vector<std::string> said;
            const std::vector<AgentClient::Item>& items = panel.client().items();
            for (std::size_t index = before; index < items.size(); ++index)
            {
                if (items[index].kind == AgentClient::Item::Kind::User || items[index].kind == AgentClient::Item::Kind::Agent)
                {
                    said.push_back(items[index].text);
                }
            }
            const std::vector<std::string> expected{"first in line", "echo: first in line", "second in line", "echo: second in line"};
            CHECK(said.size() >= 4 && std::vector<std::string>(said.end() - 4, said.end()) == expected);
        }
        CHECK(panel.client().state() == AgentClient::State::Ready && ui.find("Send", "Agent") != nullptr && ui.find("Queue", "Agent") == nullptr);

        // A turn the agent could not take at all: what waits does not follow it into the
        // same answer, and is back in the field.
        ui.frames(2);
        write("wait");
        ui.press(ImGuiKey_Enter);
        CHECK(drawUntil(ui, [&]() { return panel.client().state() == AgentClient::State::Working; }));
        write("error");
        ui.press(ImGuiKey_Enter);
        write("after the error");
        ui.press(ImGuiKey_Enter);
        CHECK(panel.queued() == 2);
        if (const UiHarness::Item* stop = ui.find("Stop", "Agent"))
        {
            ui.click(*stop);
        }
        CHECK(drawUntil(ui, [&]() { return panel.queued() == 0 && settled() && panel.client().stopReason() == "error"; }));
        ui.frames(3);
        CHECK(panel.written() == "after the error" && lastAgentText() != "echo: after the error");
        CHECK(panel.client().state() == AgentClient::State::Ready);
        // Sent again by the user, it goes: the agent is asked once more.
        ui.press(ImGuiKey_Enter);
        CHECK(drawUntil(ui, [&]() { return settled() && lastAgentText() == "echo: after the error"; }));
        CHECK(panel.written().empty() && panel.client().stopReason() == "end_turn");

        // The agent's program ends while messages wait: they are back in the field, before
        // what was being written, to be sent again. (Stop left the keys with the field.)
        ui.frames(2);
        write("wait");
        ui.press(ImGuiKey_Enter);
        CHECK(drawUntil(ui, [&]() { return panel.client().state() == AgentClient::State::Working; }));
        write("kept one");
        ui.press(ImGuiKey_Enter);
        write("kept two");
        ui.press(ImGuiKey_Enter);
        write("being written");
        CHECK(panel.queued() == 2 && panel.written() == "being written");
        panel.client().stop();
        ui.frames(3);
        CHECK(panel.queued() == 0 && panel.written() == "kept one\n\nkept two\n\nbeing written");
        CHECK(panel.client().state() == AgentClient::State::Stopped);
    }
    else
    {
        CHECK(false);
    }

    // ---- The conversation is gone on with after the agent's program has ended, as after
    // the editor was closed: the agent is asked to bring it back, and tells it again.
    {
        ui.frames(3);
        window = ui.findWindow("Agent");
        const AgentKeptSession* last = panel.keptSession(context);
        CHECK(last != nullptr && last->sessionId == "sess_1" && last->title == "hello");
        // In the list of those kept, known by its words, with a cross that forgets it.
        const UiHarness::Item* goOn = ui.find("hello##sess_1", "Agent");
        CHECK(reachable(goOn, window) && reachable(ui.find("x##forget", "Agent"), window));
        keepPicture(ui, "agent-9-go-on");
        if (goOn)
        {
            ui.click(*goOn);
        }
        CHECK(drawUntil(ui, settled));
        CHECK(panel.client().state() == AgentClient::State::Ready && panel.client().resumed() && panel.client().sessionId() == "sess_1");
        // What the agent told again, and nothing of the conversation that was on the window.
        const std::vector<AgentClient::Item>& items = panel.client().items();
        CHECK(items.size() == 5 && items[0].kind == AgentClient::Item::Kind::User && items[0].text == "an earlier question" &&
              items[4].text == "the last answer");
        CHECK(ui.find("hello##sess_1", "Agent") == nullptr && ui.find("x##forget", "Agent") == nullptr);
        // It goes on: the next message is part of it, and it is still the one kept.
        panel.submit(context, "alpha beta");
        CHECK(answered("echo: alpha beta") && panel.client().items().size() == 7);
        CHECK(keptOnDisk.sessions.size() == 1 && keptOnDisk.sessions[0].sessionId == "sess_1" && keptOnDisk.sessions[0].title == "an earlier question");
        ui.frames(2);
        keepPicture(ui, "agent-10-gone-on");
        // Forgotten: the offer goes, and so does what was kept.
        panel.client().stop();
        ui.frames(3);
        CHECK(ui.find("an earlier question##sess_1", "Agent") != nullptr);
        if (const UiHarness::Item* forget = ui.find("x##forget", "Agent"))
        {
            ui.click(*forget);
            ui.frames(2);
        }
        else
        {
            CHECK(false);
        }
        CHECK(keptOnDisk.sessions.empty() && panel.keptSession(context) == nullptr && ui.find("x##forget", "Agent") == nullptr);

        // A conversation asked for that the agent no longer has. A message written while it
        // was looked for was meant for it: it is not sent by itself to the one the agent
        // began in its place, and what is kept stays kept until the user sends something.
        {
            AgentPanel gone;
            gone.load = panel.load;
            const AgentProfile* chosen = gone.settings().current();
            CHECK(chosen != nullptr);
            AgentKeptSession lost;
            lost.project = context.project.lexically_normal().generic_u8string();
            lost.agent = chosen ? chosen->name : std::string();
            lost.sessionId = "sess_gone";
            lost.title = "of before";
            keptOnDisk.sessions.push_back(lost);
            keptFor(gone);
            shown = &gone;
            ui.frames(3);
            CHECK(gone.open && gone.keptSession(context) != nullptr);
            const UiHarness::Item* again = ui.find("of before##sess_gone", "Agent");
            CHECK(again != nullptr);
            if (again)
            {
                ui.click(*again);
            }
            CHECK(gone.client().state() == AgentClient::State::Starting);
            gone.submit(context, "for the one of before");
            CHECK(drawUntil(ui, [&]() { return gone.client().state() == AgentClient::State::Ready; }));
            ui.frames(3);
            CHECK(!gone.client().resumed() && gone.written() == "for the one of before");
            bool said = false;
            for (const AgentClient::Item& item : gone.client().items())
            {
                said = said || item.kind == AgentClient::Item::Kind::User;
            }
            CHECK(!said);
            CHECK(keptOnDisk.sessions.size() == 1 && keptOnDisk.sessions[0].sessionId == "sess_gone");
            // Sent by the user, it goes to the new conversation, which is then the one kept.
            gone.submit(context, "hello");
            CHECK(drawUntil(ui, [&]() { return keptOnDisk.sessions.size() == 2 && keptOnDisk.sessions.back().sessionId == "sess_1"; }));
            CHECK(keptOnDisk.sessions.size() == 2 && keptOnDisk.sessions.back().title == "hello" && keptOnDisk.sessions.back().when > 0 &&
                  keptOnDisk.sessions.front().sessionId == "sess_gone");
            shown = &panel;
            gone.shutdown();
            keptOnDisk.sessions.clear();
        }

        // Several conversations kept: those of the chosen agent in this project are listed,
        // the last one first, and not those of another agent or of another project. One
        // chosen is gone on with, and is then the last; one is forgotten by its cross.
        {
            AgentPanel many;
            many.load = panel.load;
            const AgentProfile* chosen = many.settings().current();
            const std::string agent = chosen ? chosen->name : std::string();
            const std::string project = context.project.lexically_normal().generic_u8string();
            const auto keptAs = [&](const std::string& ofProject, const std::string& ofAgent, const char* id, const char* title, long long when) {
                AgentKeptSession session;
                session.project = ofProject;
                session.agent = ofAgent;
                session.sessionId = id;
                session.title = title;
                session.when = when;
                keptOnDisk.sessions.push_back(session);
            };
            keptAs(project, agent, "sess_kept", "older words", 1700000000);
            keptAs(project, "Another agent", "sess_other", "of another agent", 1700000100);
            keptAs(project + "/elsewhere", agent, "sess_far", "of another project", 1700000200);
            keptAs(project, agent, "sess_1", "newer words", 1700000300);
            keptFor(many);
            shown = &many;
            ui.frames(3);
            const std::vector<AgentKeptSession> listed = many.keptSessions(context);
            CHECK(listed.size() == 2 && listed[0].sessionId == "sess_1" && listed[1].sessionId == "sess_kept");
            const UiHarness::Item* newer = ui.find("newer words##sess_1", "Agent");
            const UiHarness::Item* older = ui.find("older words##sess_kept", "Agent");
            CHECK(newer != nullptr && older != nullptr && newer->min.y < older->min.y && ui.findAll("x##forget", "Agent").size() == 2);
            CHECK(ui.find("of another agent##sess_other", "Agent") == nullptr && ui.find("of another project##sess_far", "Agent") == nullptr);
            keepPicture(ui, "agent-11-earlier");
            if (older)
            {
                ui.click(*older);
            }
            CHECK(drawUntil(ui, [&]() { return many.client().state() == AgentClient::State::Ready; }));
            CHECK(many.client().resumed() && many.client().sessionId() == "sess_kept");
            // Brought back, it is the last one kept, by the words it was begun with, which
            // the agent told again; and it stays so as it goes on.
            ui.frames(2);
            CHECK(keptOnDisk.sessions.size() == 4 && keptOnDisk.sessions.back().sessionId == "sess_kept" &&
                  keptOnDisk.sessions.back().title == "an earlier question" && keptOnDisk.sessions.back().when > 1700000300);
            many.submit(context, "alpha beta");
            CHECK(drawUntil(ui, [&]() { return many.client().state() == AgentClient::State::Ready && many.client().items().size() >= 7; }));
            CHECK(keptOnDisk.sessions.size() == 4 && keptOnDisk.sessions.back().sessionId == "sess_kept");
            // Stopped, it is the first of the list; its cross forgets it and nothing else.
            many.client().stop();
            ui.frames(3);
            const std::vector<const UiHarness::Item*> crosses = ui.findAll("x##forget", "Agent");
            CHECK(crosses.size() == 2 && ui.find("an earlier question##sess_kept", "Agent") != nullptr);
            if (!crosses.empty())
            {
                ui.click(*crosses.front());
                ui.frames(2);
            }
            CHECK(keptOnDisk.sessions.size() == 3 && many.keptSessions(context).size() == 1 && many.keptSessions(context)[0].sessionId == "sess_1");
            CHECK(ui.find("an earlier question##sess_kept", "Agent") == nullptr && ui.find("newer words##sess_1", "Agent") != nullptr);
            shown = &panel;
            many.shutdown();
            keptOnDisk.sessions.clear();
        }

        // What is kept, by itself: no more than twenty for an agent in a project, the
        // oldest of them going first; one kept again is the last; and when each was kept
        // is written and read back.
        {
            AgentPanelKept kept;
            for (int i = 0; i < 25; ++i)
            {
                AgentKeptSession session;
                session.project = "p";
                session.agent = i == 3 ? "other" : "a";
                session.sessionId = "s" + std::to_string(i);
                session.title = "words " + std::to_string(i);
                session.when = 100 + i;
                CHECK(kept.keep(session));
            }
            CHECK(kept.of("p", "a").size() == AgentPanelKept::kMostEach && kept.of("p", "other").size() == 1 && kept.sessions.size() == 21);
            CHECK(kept.of("p", "a").front().sessionId == "s24" && kept.of("p", "a").back().sessionId == "s5" && kept.find("p", "a")->sessionId == "s24");
            AgentKeptSession again = kept.of("p", "a").back();
            again.when = 999;
            CHECK(kept.keep(again) && !kept.keep(again) && kept.find("p", "a")->sessionId == "s5" && kept.of("p", "a").size() == AgentPanelKept::kMostEach);
            CHECK(kept.forget("p", "a", "s24") && !kept.forget("p", "a", "s24") && !kept.forget("p", "other", "s5"));
            const AgentPanelKept read = agentPanelKeptFromJson(agentPanelKeptToJson(kept));
            CHECK(read.sessions.size() == kept.sessions.size() && read.find("p", "a")->sessionId == "s5" && read.find("p", "a")->when == 999);
            CHECK(read.of("p", "other").size() == 1 && read.of("p", "other")[0].when == 103);
        }
    }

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

    // ---- The next run of the editor: the panel was shown when the last one ended, and is
    // shown again by itself. Closed, it stays closed in the run after that.
    {
        CHECK(keptOnDisk.open);
        AgentPanel next;
        next.load = panel.load;
        keptFor(next);
        CHECK(!next.open);
        shown = &next;
        ui.frames(3);
        CHECK(next.open && ui.findWindow("Agent") != nullptr);
        next.open = false;
        ui.frames(2);
        CHECK(!keptOnDisk.open);
        AgentPanel after;
        after.load = panel.load;
        keptFor(after);
        shown = &after;
        ui.frames(3);
        CHECK(!after.open && ui.findWindow("Agent") == nullptr);
        shown = &panel;
        next.shutdown();
        after.shutdown();
    }
}

// ---- The start window (ProjectStart): which projects it offers, and what its buttons do.

void makeProject(const std::filesystem::path& folder, bool scene = true)
{
    std::error_code ec;
    std::filesystem::create_directories(folder, ec);
    std::ofstream(folder / "project.json") << "{}";
    if (scene)
    {
        std::ofstream(folder / "scene.json") << "{}";
    }
}

void testProjectStart()
{
    namespace fs = std::filesystem;
    std::error_code ec;
    const fs::path base = g_project.parent_path() / "start";
    const fs::path work = base / "work";
    const fs::path other = base / "other place";
    const fs::path documents = base / "documents";
    makeProject(work / "Alpha");
    makeProject(work / "beta");
    makeProject(work / "Gamma" / "Content");
    makeProject(work / "NoScene", false);
    makeProject(work / ".hidden");
    fs::create_directories(work / "Plain", ec);
    fs::create_directories(work / "NewProject", ec);
    std::ofstream(work / "a file.txt") << "x";
    makeProject(other / "Delta");
    makeProject(other / "Epsilon");
    makeProject(base / "engine" / "Content");
    fs::create_directories(documents, ec);

    // A project's name, and the folder it is kept in beside others: the Content folder of
    // something is known by that something.
    CHECK(projectStartName(work / "Alpha") == "Alpha" && projectStartName(work / "Gamma" / "Content") == "Gamma/Content");
    CHECK(projectStartName(work / "Alpha" / "") == "Alpha");
    CHECK(projectWorkFolder(work / "Alpha") == work && projectWorkFolder(work / "Gamma" / "Content") == work);
    CHECK(projectWorkFolder(work / "Alpha" / "") == work);

    // The projects of a folder, by name: a folder with no scene, a hidden one, one that is
    // no project and a file are none.
    {
        const std::vector<fs::path> found = projectsInFolder(work);
        CHECK(found.size() == 3);
        if (found.size() == 3)
        {
            CHECK(found[0] == work / "Alpha" && found[1] == work / "beta" && found[2] == work / "Gamma" / "Content");
        }
        CHECK(projectsInFolder(work, 2).size() == 2);
        CHECK(projectsInFolder(base / "nowhere").empty() && projectsInFolder(work / "a file.txt").empty());
    }

    ProjectStartContext context;
    context.recent = {work / "beta", other / "Delta", work / "beta" / ""};
    context.sample = base / "engine" / "Content";
    context.newProjectFolder = documents;
    std::vector<unsigned short> asked;
    context.portOf = [](const fs::path& project) -> unsigned short {
        const std::string name = project.filename().u8string();
        return name == "Delta" || name == "Alpha" ? 1400 : (name == "beta" ? 1313 : 1500);
    };
    context.portTaken = [&](unsigned short port) {
        asked.push_back(port);
        return port == 1400;
    };

    // What is offered: the recent ones first, in their order and each once however it is
    // written; then the project beside the editor; then those beside each recent one.
    {
        const std::vector<ProjectStartEntry> entries = gatherProjectStart(context);
        std::vector<std::string> names;
        for (const ProjectStartEntry& entry : entries)
        {
            names.push_back((entry.recent ? "*" : "") + entry.name);
        }
        const std::vector<std::string> expected{"*beta", "*Delta", "engine/Content", "Alpha", "Gamma/Content", "Epsilon"};
        CHECK(names == expected);
        if (names == expected)
        {
            CHECK(entries[0].folder == work / "beta" && entries[0].foundIn.empty() && entries[1].foundIn.empty());
            CHECK(entries[2].foundIn == base.u8string() && entries[3].foundIn == work.u8string() && entries[5].foundIn == other.u8string());
            CHECK(entries[4].folder == work / "Gamma" / "Content" && entries[4].shown == (work / "Gamma" / "Content").u8string());
            // The port of each, and whether it is taken: a port is asked about once.
            CHECK(entries[0].port == 1313 && !entries[0].portTaken && entries[1].port == 1400 && entries[1].portTaken);
            CHECK(entries[3].port == 1400 && entries[3].portTaken && entries[5].port == 1500 && !entries[5].portTaken);
        }
        CHECK(asked.size() == 3);
    }
    // With no recent project, those of the folder new projects are made in; and with
    // nobody to say, no port.
    {
        ProjectStartContext first;
        first.newProjectFolder = other;
        const std::vector<ProjectStartEntry> entries = gatherProjectStart(first);
        CHECK(entries.size() == 2);
        if (entries.size() == 2)
        {
            CHECK(entries[0].name == "Delta" && !entries[0].recent && entries[0].port == 0 && !entries[0].portTaken);
            CHECK(entries[1].name == "Epsilon" && entries[1].foundIn == other.u8string());
        }
        // A sample that is no project is not offered.
        first.sample = work / "Plain";
        CHECK(gatherProjectStart(first).size() == 2);
    }

    // What the window asks of the editor, played here.
    std::vector<fs::path> opened;
    std::string openError;
    context.open = [&](const fs::path& folder, std::string& error) {
        opened.push_back(folder);
        error = openError;
        return openError.empty();
    };
    fs::path picked;
    int pickAsked = 0;
    context.pickFolder = [&](fs::path& folder) {
        ++pickAsked;
        folder = picked;
        return !picked.empty();
    };
    struct Made
    {
        fs::path parent;
        std::string name;
    };
    std::vector<Made> made;
    std::string makeError;
    context.createProject = [&](const fs::path& parent, const std::string& name, fs::path& out, std::string& error) {
        made.push_back({parent, name});
        error = makeError;
        out = parent / fs::u8path(name);
        return makeError.empty();
    };

    {
        UiHarness ui(860, 560);
        ProjectStart start;
        ProjectStart::Result result = ProjectStart::Result::None;
        ui.draw = [&]() {
            const ProjectStart::Result now = start.draw(context);
            if (now != ProjectStart::Result::None)
            {
                result = now;
            }
        };
        ui.frames(3);
        const auto press = [&](const char* label) {
            const UiHarness::Item* item = ui.find(label, "Start");
            CHECK(item != nullptr);
            if (item)
            {
                ui.click(*item);
            }
            return item != nullptr;
        };
        const auto writeIn = [&](const char* field, const std::string& text) {
            const UiHarness::Item* item = ui.find(field, "Start");
            CHECK(item != nullptr);
            if (item)
            {
                ui.click(ImVec2(item->min.x + 12.f, item->middle().y));
                ui.press(ImGuiKey_A, ImGuiMod_Ctrl);
                ui.press(ImGuiKey_Delete);
                ui.type(text);
            }
        };

        // The window is the whole of what it is drawn to, with a row for each project in
        // the order they are offered, and the buttons under them.
        const UiHarness::Item* window = ui.findWindow("Start");
        CHECK(window != nullptr);
        if (window)
        {
            CHECK(nearTo(window->min.x, 0.f) && nearTo(window->min.y, 0.f) && nearTo(window->width(), 860.f) && nearTo(window->height(), 560.f));
        }
        {
            float last = 0.f;
            bool ordered = true;
            for (const char* name : {"beta", "Delta", "engine/Content", "Alpha", "Gamma/Content", "Epsilon"})
            {
                const UiHarness::Item* row = ui.find(name, "Start");
                ordered = ordered && row != nullptr && row->inView() && row->min.y > last;
                last = row ? row->min.y : last;
            }
            CHECK(ordered);
        }
        CHECK(ui.find("NoScene", "Start") == nullptr && ui.find("Plain", "Start") == nullptr && ui.find(".hidden", "Start") == nullptr);
        for (const char* button : {"New Project...", "Open Project...", "Refresh", "Quit"})
        {
            const UiHarness::Item* item = ui.find(button, "Start");
            CHECK(item != nullptr && item->inView());
        }
        // The fields of a new project are not there until they are asked for.
        CHECK(ui.find("Create", "Start") == nullptr && ui.find("##name", "Start") == nullptr);
        keepPicture(ui, "start-1-projects");

        // The filter keeps the rows whose name or folder has what is written, whatever the
        // case of its letters.
        writeIn("##filter", "GAM");
        ui.frames(2);
        CHECK(ui.find("Gamma/Content", "Start") != nullptr && ui.find("Alpha", "Start") == nullptr && ui.find("beta", "Start") == nullptr);
        writeIn("##filter", "other place");
        ui.frames(2);
        CHECK(ui.find("Delta", "Start") != nullptr && ui.find("Epsilon", "Start") != nullptr && ui.find("Alpha", "Start") == nullptr);
        writeIn("##filter", "no such project");
        ui.frames(2);
        CHECK(ui.find("Delta", "Start") == nullptr && ui.find("beta", "Start") == nullptr);
        writeIn("##filter", "");
        ui.frames(2);
        CHECK(ui.find("Alpha", "Start") != nullptr && ui.find("beta", "Start") != nullptr);

        // A row pressed asks the editor to open its folder. One the editor does not take
        // leaves the window as it was, with why.
        openError = "That folder holds no project.";
        press("Alpha");
        ui.frames(2);
        CHECK(opened.size() == 1 && opened.back() == work / "Alpha" && result == ProjectStart::Result::None);
        CHECK(start.error() == "That folder holds no project." && start.opened().empty());
        keepPicture(ui, "start-2-refused");
        openError.clear();
        press("Gamma/Content");
        CHECK(opened.size() == 2 && opened.back() == work / "Gamma" / "Content" && result == ProjectStart::Result::Opened);
        CHECK(start.opened() == work / "Gamma" / "Content" && start.error().empty());
        result = ProjectStart::Result::None;

        // Open Project asks the system for a folder: none chosen opens nothing, and one
        // chosen is given to the editor as it is.
        press("Open Project...");
        CHECK(pickAsked == 1 && opened.size() == 2 && result == ProjectStart::Result::None);
        picked = other / "Epsilon";
        press("Open Project...");
        CHECK(pickAsked == 2 && opened.size() == 3 && opened.back() == other / "Epsilon" && result == ProjectStart::Result::Opened);
        result = ProjectStart::Result::None;

        // New Project shows its fields: beside the last project, under a name no folder
        // there has ("NewProject" is one).
        press("New Project...");
        ui.frames(2);
        CHECK(ui.find("##name", "Start") != nullptr && ui.find("##location", "Start") != nullptr && ui.find("Cancel", "Start") != nullptr);
        for (const char* button : {"New Project...", "Open Project...", "Refresh", "Quit", "Create"})
        {
            const UiHarness::Item* item = ui.find(button, "Start");
            CHECK(item != nullptr && item->inView());
        }
        keepPicture(ui, "start-3-new-project");
        press("Create");
        CHECK(made.size() == 1 && result == ProjectStart::Result::Opened);
        if (made.size() == 1)
        {
            CHECK(made[0].parent == work && made[0].name == "NewProject2" && opened.back() == work / "NewProject2");
        }
        result = ProjectStart::Result::None;

        // A name written, with blanks round it, and Enter: made under that name.
        writeIn("##name", "  My Game ");
        ui.press(ImGuiKey_Enter);
        CHECK(made.size() == 2 && made.back().name == "My Game" && made.back().parent == work && result == ProjectStart::Result::Opened);
        result = ProjectStart::Result::None;
        ui.frames(2);

        // One that cannot be made says why and opens nothing; no name asks for one, and
        // nothing is made.
        makeError = "A folder of that name is there already.";
        press("Create");
        ui.frames(2);
        CHECK(made.size() == 3 && result == ProjectStart::Result::None && start.error() == "A folder of that name is there already.");
        CHECK(opened.size() == 5 && ui.find("Create", "Start") != nullptr);
        makeError.clear();
        writeIn("##name", "   ");
        press("Create");
        ui.frames(2);
        CHECK(made.size() == 3 && result == ProjectStart::Result::None && start.error() == "A new project needs a name.");

        // The button beside Location asks the system for the folder.
        writeIn("##name", "Elsewhere");
        picked = other;
        press("...");
        ui.frames(2);
        press("Create");
        CHECK(made.size() == 4 && result == ProjectStart::Result::Opened);
        if (made.size() == 4)
        {
            CHECK(made.back().parent == other && made.back().name == "Elsewhere");
        }
        result = ProjectStart::Result::None;
        ui.frames(2);

        // Cancel takes the fields away.
        press("Cancel");
        ui.frames(2);
        CHECK(ui.find("Create", "Start") == nullptr && ui.find("##name", "Start") == nullptr && ui.find("New Project...", "Start") != nullptr);

        // A project made on the disk meanwhile is there after Refresh, and the ports are
        // asked about again.
        makeProject(work / "Zeta");
        ui.frames(2);
        CHECK(ui.find("Zeta", "Start") == nullptr);
        const std::size_t askedBefore = asked.size();
        press("Refresh");
        ui.frames(2);
        CHECK(ui.find("Zeta", "Start") != nullptr && asked.size() > askedBefore);

        // Quit leaves with no project.
        CHECK(result == ProjectStart::Result::None);
        press("Quit");
        CHECK(result == ProjectStart::Result::Closed);
    }

    // With no project to offer, the fields of a new one are there at once: the first
    // project, in the folder the editor names for it.
    {
        ProjectStartContext first;
        first.newProjectFolder = documents;
        first.createProject = context.createProject;
        first.open = context.open;
        UiHarness ui(860, 560);
        ProjectStart start;
        ProjectStart::Result result = ProjectStart::Result::None;
        ui.draw = [&]() {
            const ProjectStart::Result now = start.draw(first);
            if (now != ProjectStart::Result::None)
            {
                result = now;
            }
        };
        ui.frames(3);
        CHECK(start.entries().empty() && ui.find("##name", "Start") != nullptr);
        // Nobody to ask for a folder: no button that would.
        CHECK(ui.find("Open Project...", "Start") == nullptr && ui.find("...", "Start") == nullptr && ui.find("Quit", "Start") != nullptr);
        keepPicture(ui, "start-4-first");
        const std::size_t before = made.size();
        if (const UiHarness::Item* create = ui.find("Create", "Start"))
        {
            ui.click(*create);
        }
        CHECK(made.size() == before + 1 && result == ProjectStart::Result::Opened);
        if (made.size() == before + 1)
        {
            CHECK(made.back().parent == documents && made.back().name == "FirstProject" && start.opened() == documents / "FirstProject");
        }
    }

    // Whether a port of this computer is taken, asked of the system: one a program listens
    // on as the editor does, letting its address be used again, and the same port let go.
    {
#ifdef _WIN32
        WSADATA data{};
        const bool network = WSAStartup(MAKEWORD(2, 2), &data) == 0;
        CHECK(network);
#endif
        const Socket listener = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        CHECK(listener != kNoSocket);
        int yes = 1;
        ::setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_port = 0;
        ::inet_pton(AF_INET, "127.0.0.1", &address.sin_addr);
        const bool listening =
            ::bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0 && ::listen(listener, 4) == 0;
        CHECK(listening);
#ifdef _WIN32
        int length = sizeof(address);
#else
        socklen_t length = sizeof(address);
#endif
        unsigned short port = 0;
        if (::getsockname(listener, reinterpret_cast<sockaddr*>(&address), &length) == 0)
        {
            port = ntohs(address.sin_port);
        }
        CHECK(port != 0 && localPortTaken(port));
        closeNow(listener);
        CHECK(!localPortTaken(port) && !localPortTaken(0));

        // The port the editor's MCP server listens on is its own. A second one that asks
        // for it is refused and told why, and so is a program that asks as editors did
        // before, letting its address be used again, which on Windows was given the port
        // and listened beside the first.
        const auto portOf = [](unsigned long long held) -> unsigned short {
            sockaddr_in bound{};
#ifdef _WIN32
            int size = sizeof(bound);
#else
            socklen_t size = sizeof(bound);
#endif
            return ::getsockname(static_cast<Socket>(held), reinterpret_cast<sockaddr*>(&bound), &size) == 0 ? ntohs(bound.sin_port)
                                                                                                           : static_cast<unsigned short>(0);
        };
        std::string why;
        bool taken = true;
        const unsigned long long first = listenOnLocalPort(0, why, &taken);
        CHECK(first != kNoLocalListener && why.empty() && !taken);
        const unsigned short own = first != kNoLocalListener ? portOf(first) : static_cast<unsigned short>(0);
        CHECK(own != 0 && localPortTaken(own));
        if (own != 0)
        {
            const unsigned long long second = listenOnLocalPort(own, why, &taken);
            CHECK(second == kNoLocalListener && taken);
            CHECK(why == "port " + std::to_string(own) + " is in use by another program");
            closeLocalListener(second);

            const Socket older = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            ::setsockopt(older, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
            sockaddr_in same{};
            same.sin_family = AF_INET;
            same.sin_port = htons(own);
            ::inet_pton(AF_INET, "127.0.0.1", &same.sin_addr);
            CHECK(older != kNoSocket && ::bind(older, reinterpret_cast<sockaddr*>(&same), sizeof(same)) != 0);
            closeNow(older);

            // It listens: a client is taken. Let go of with the client still there, as when
            // the server is stopped in the middle of a call, the port is to be had again at
            // once: Start MCP after Stop MCP, and an editor opened again on its project.
            const Socket client = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
            CHECK(client != kNoSocket && ::connect(client, reinterpret_cast<sockaddr*>(&same), sizeof(same)) == 0);
            CHECK(readable(static_cast<Socket>(first), 2000));
            const Socket served = ::accept(static_cast<Socket>(first), nullptr, nullptr);
            CHECK(served != kNoSocket);
            closeNow(served);
            closeLocalListener(first);
            CHECK(!localPortTaken(own));
            const unsigned long long again = listenOnLocalPort(own, why, &taken);
            CHECK(again != kNoLocalListener && !taken && why.empty());
            closeNow(client);
            closeLocalListener(again);
            CHECK(!localPortTaken(own));
        }
        else
        {
            closeLocalListener(first);
        }
        closeLocalListener(kNoLocalListener);
#ifdef _WIN32
        if (network)
        {
            WSACleanup();
        }
#endif
    }
    fs::remove_all(base, ec);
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
    testMacFileTypes();
    testProjectFileMove();
    testRemoteDebugLink();
    testHarness();
    testAgentPathNamed();
    testAgentPanel();
    testProjectStart();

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
