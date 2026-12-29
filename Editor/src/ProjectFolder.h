#pragma once

#include <nlohmann/json_fwd.hpp>

#include <filesystem>
#include <string>
#include <vector>

// Recent projects live outside every project, so switching does not drop the list.

// Import originals. Content listings skip this folder by name. It stays in the project and in git.
// File > Build Game does not copy it.
inline constexpr const char* kProjectSourceFolder = "Source";

// Player packages live under this folder. Content listings skip it.
inline constexpr const char* kProjectBuildFolder = "Build";

// Windows player package: Build/Windows/<name>.exe. A web package does not delete it.
inline constexpr const char* kProjectWindowsFolder = "Windows";

// Gameplay .h/.cpp compiled into GameBehaviours.dll. File > Build Game does not copy it.
inline constexpr const char* kProjectBehavioursFolder = "Behaviours";

// Web player package under Build/Web. A Windows package does not copy a project
// folder of this name and does not delete Build/Web.
inline constexpr const char* kProjectWebFolder = "Web";

// Cooked meshes, textures, and clips. project.json stays in the project root, so stored
// paths look like Content/cube.mhmesh. File > Build Game copies this folder as-is.
inline constexpr const char* kProjectContentFolder = "Content";

// The engine's splash picture and icon. A new project gets a copy of each in its Content
// folder, the first as its splash screen and the second as its Windows icon.
inline constexpr const char* kEngineSplashFile = "engine_splash.png";
inline constexpr const char* kEngineIconFile = "engine_icon.png";

inline std::filesystem::path projectContentDir(const std::filesystem::path& projectRoot)
{
    return projectRoot / kProjectContentFolder;
}

inline std::string projectContentRelative(const std::string& fileName)
{
    return std::string(kProjectContentFolder) + "/" + fileName;
}

// True when a project-relative path is the Source folder or something inside it.
inline bool isProjectSourceRelative(const std::filesystem::path& relativeToProject)
{
    if (relativeToProject.empty())
    {
        return false;
    }
    return *relativeToProject.begin() == kProjectSourceFolder;
}

// True when a project-relative path is the Build folder or something inside it.
inline bool isProjectBuildRelative(const std::filesystem::path& relativeToProject)
{
    if (relativeToProject.empty())
    {
        return false;
    }
    return *relativeToProject.begin() == kProjectBuildFolder;
}

// True when a project-relative path is the Web folder or something inside it.
inline bool isProjectWebRelative(const std::filesystem::path& relativeToProject)
{
    if (relativeToProject.empty())
    {
        return false;
    }
    return *relativeToProject.begin() == kProjectWebFolder;
}

std::string pathToUtf8(const std::filesystem::path& path);
std::filesystem::path pathFromUtf8(const std::string& text);

inline std::filesystem::path projectCookedPath(const std::filesystem::path& projectRoot, const std::string& fileName)
{
    return projectContentDir(projectRoot) / pathFromUtf8(fileName);
}

bool pathIsInsideDirectory(const std::filesystem::path& child, const std::filesystem::path& parent);

// Reads the editor hub. Missing file → false. Drops entries whose folder is gone.
bool readEditorHub(std::filesystem::path& lastProject, std::vector<std::filesystem::path>& recent);
void rememberProject(const std::filesystem::path& root);

// A file of the user's that the editor keeps beside its list of projects, outside every
// project and outside the editor's own folder. `editorUserFile` says where one is; its folder
// may not be made yet. Reading gives an empty object when the file is missing or is no JSON
// object.
std::filesystem::path editorUserFile(const char* name);
nlohmann::json readEditorUserFile(const char* name);
bool writeEditorUserFile(const char* name, const nlohmann::json& json);

// Starts another Editor.exe on projectRoot. The child gets --wait-pid for this process,
// and --mcp-port when mcpPort is not 0; with 0 it takes the port from the project's
// .mcp.json (see projectMcpPort). This process still has to exit. On failure, error is a
// short sentence.
bool relaunchEditor(
    const std::filesystem::path& projectRoot,
    unsigned short mcpPort,
    std::string& error);

// Copies ui/pause.json, ui/ui_atlas.png, and ui/fonts/default into projectRoot.
// Returns false with an empty error when engineContent has no pause document.
// Returns false with error set when a copy fails.
bool copyBuiltinPauseUi(
    const std::filesystem::path& engineContent,
    const std::filesystem::path& projectRoot,
    std::string& error);

// When ui/pause.json exists and the catalog has no prefab id "pause", appends that asset.
// Rewrites project.json only in that case.
bool ensurePausePrefabAsset(const std::filesystem::path& projectRoot, std::string& error);

// When input.json exists and the catalog has no asset with type "input", appends
// {id:game_input, name:Input, file:input.json}. Rewrites project.json only in that case.
bool ensureInputAsset(const std::filesystem::path& projectRoot, std::string& error);

// Writes Behaviours/CMakeLists.txt when that file is missing. The solution configures
// under Behaviours/build, inside the game project. An existing list is left as it is.
bool ensureBehaviourSolution(const std::filesystem::path& projectRoot, std::string& error);

// What an AI agent that is started in the project folder needs, written when the project is
// created and when the editor opens it:
//   .mcp.json   starts the editor's MCP sidecar (tools/mh_editor_mcp of the engine folder)
//               on mcpPort, the port this editor listens on. The entry
//               "mostly-harmless-editor" is written or brought up to date; every other entry
//               and key of an existing file stays. A file that is not a JSON object is left
//               alone, with error set. Nothing is written when engineRoot is empty. The path
//               to the sidecar is relative when the project is inside the checkout, so a
//               sample project's file is the same on every machine.
//   AGENTS.md   what the project is, how to work on it through the editor, what is where.
//   CLAUDE.md   one line that takes AGENTS.md in, for the agents that read that name.
//   .claude/settings.json   lets Claude Code call the editor's tools that only read
//               (kProjectReadOnlyTools) without asking each time. A tool that changes the
//               project, or writes a file, still asks.
// The two notes and the settings are written only when missing: they are the user's to change.
// A file is rewritten only when its text changes.
inline constexpr const char* kProjectMcpServerName = "mostly-harmless-editor";
// The port the editor's MCP server listens on when nothing names another.
inline constexpr unsigned short kDefaultMcpPort = 1313;
bool ensureAgentFiles(
    const std::filesystem::path& projectRoot,
    const std::filesystem::path& engineRoot,
    unsigned short mcpPort,
    std::string& error);

// The port the project's .mcp.json gives the editor's sidecar: MH_EDITOR_PORT in the env of
// its "mostly-harmless-editor" entry, a string or a number from 1 to 65535. 0 when the file,
// the entry or the value is missing or not valid. The editor opens a project on this port
// unless --mcp-port says otherwise, so an agent started there finds it.
unsigned short projectMcpPort(const std::filesystem::path& projectRoot);

// Stem for the packaged player. Trims spaces, strips one trailing ".exe", and uses the
// same Windows file rules as a project folder name. stemOut has no extension.
// A stem longer than 120 characters fails.
bool normalizeExecutableStem(std::string raw, std::string& stemOut, std::string& error);

// Creates parent/name with project.json, scene.json, input.json, Behaviours/, and ui/audio/prefabs.
// Fails if the destination exists and is not an empty directory.
// input.json holds the pause action and nothing else. inputTemplate names the input.json of the
// engine's Content folder, which is where the files below are copied from; empty copies none.
// When it sits next to ui/pause.json, the new project gets the pause menu prefab.
// The behaviour copy is PauseMenu only. DevCommands stays in the sample project.
// When Content/engine_splash.png and Content/engine_icon.png sit beside that template, the new
// project gets both in its Content folder, with the splash screen and the Windows icon set to them.
// With a template, the agent files of ensureAgentFiles are written too, .mcp.json on kDefaultMcpPort.
bool createProjectFolder(
    const std::filesystem::path& parent,
    const std::string& name,
    std::filesystem::path& outRoot,
    std::string& error,
    const std::filesystem::path& inputTemplate = {});
