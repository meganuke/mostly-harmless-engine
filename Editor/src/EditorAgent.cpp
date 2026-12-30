// The editor's side of the agent panel (AgentPanel): what the panel is told of the project,
// the font the conversation is written in, and where the user's agents are kept.

#include "Editor.h"

#include "NativeDialog.h"
#include "ProjectFolder.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Paths.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <system_error>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace
{
// Beside the editor's list of projects, outside every project.
const char* const kAgentSettingsFile = "agents.json";
// Whether the panel was shown, and the last conversation of each agent in each project.
const char* const kAgentKeptFile = "agent-panel.json";

// Where a picture pasted from the clipboard is written, to go with a message as a file: in
// a folder of the user's own for what does not last, a name for each. Nothing when there is
// no such folder.
std::filesystem::path pastedPictureFile()
{
    static int count = 0;
    std::error_code ec;
#ifdef _WIN32
    // The temporary folder is the user's own.
    const std::filesystem::path folder = std::filesystem::temp_directory_path(ec) / "mh-agent-pasted";
#else
    // The temporary folder may be everybody's: the folder the session has for the user
    // alone, or one named for the user, which nobody else reads or writes in.
    std::filesystem::path folder;
    if (const char* own = std::getenv("XDG_RUNTIME_DIR"); own && own[0] == '/')
    {
        folder = std::filesystem::path(own) / "mh-agent-pasted";
    }
    else
    {
        folder = std::filesystem::temp_directory_path(ec) / ("mh-agent-pasted-" + std::to_string(static_cast<unsigned long>(getuid())));
    }
    std::filesystem::create_directories(folder, ec);
    std::filesystem::permissions(folder, std::filesystem::perms::owner_all, std::filesystem::perm_options::replace, ec);
    if (ec)
    {
        // Somebody else's folder of that name: nothing is written in it.
        return {};
    }
#endif
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    const long long stamp = static_cast<long long>(std::chrono::duration_cast<std::chrono::seconds>(now).count());
    return folder / ("pasted-" + std::to_string(stamp) + "-" + std::to_string(++count) + ".png");
}

// A file the conversation names, opened as the user asked by a click on its name. The name
// came from the agent's text, so only what is read or looked at is opened with the program
// the system has for it; anything else, a program or a script among them, is shown in its
// folder and not started.
void openNamedPath(const std::filesystem::path& path)
{
    std::error_code ec;
    if (std::filesystem::is_directory(path, ec))
    {
        openFolderInFileManager(path);
        return;
    }
    std::string extension = pathToUtf8(path.extension());
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    static const char* const kRead[] = {
        ".txt",  ".md",   ".markdown", ".json", ".yaml", ".yml",  ".toml", ".ini",  ".cfg",  ".xml",  ".csv",  ".log",
        ".cpp",  ".cc",   ".cxx",      ".c",    ".h",    ".hpp",  ".hxx",  ".inl",  ".glsl", ".vert", ".frag", ".comp",
        ".wgsl", ".hlsl", ".cmake",    ".cs",   ".java", ".rs",   ".go",   ".ts",   ".tsx",  ".jsx",  ".css",  ".scss",
        ".png",  ".jpg",  ".jpeg",     ".gif",  ".webp", ".bmp",  ".tga",  ".tif",  ".tiff", ".svg",  ".psd",  ".pdf",
        ".wav",  ".ogg",  ".mp3",      ".flac", ".mp4",  ".mov",  ".webm", ".mpg",  ".avi",  ".mkv",  ".fbx",  ".obj",
        ".gltf", ".glb",  ".blend",    ".dae"};
    const bool read = std::any_of(std::begin(kRead), std::end(kRead), [&](const char* known) { return extension == known; });
    if (!read || !openPathInDefaultApp(path))
    {
        revealPathInFileManager(path);
    }
}

std::string nodePathOf(const mh::Node& node)
{
    std::vector<const mh::Node*> chain;
    for (const mh::Node* current = &node; current; current = current->parent())
    {
        chain.push_back(current);
    }
    std::string path;
    for (auto it = chain.rbegin(); it != chain.rend(); ++it)
    {
        if (!path.empty())
        {
            path.push_back('/');
        }
        path += (*it)->name();
    }
    return path;
}
} // namespace

void Editor::setUpAgentPanel()
{
    m_agentPanel.load = []() { return agentSettingsFromJson(readEditorUserFile(kAgentSettingsFile)); };
    m_agentPanel.save = [](const AgentSettings& settings) {
        if (!writeEditorUserFile(kAgentSettingsFile, agentSettingsToJson(settings)))
        {
            mh::logError("Could not write the agents' settings (%s)", kAgentSettingsFile);
        }
    };
    m_agentPanel.loadKept = []() { return agentPanelKeptFromJson(readEditorUserFile(kAgentKeptFile)); };
    m_agentPanel.saveKept = [](const AgentPanelKept& kept) {
        if (!writeEditorUserFile(kAgentKeptFile, agentPanelKeptToJson(kept)))
        {
            mh::logError("Could not write what the agent panel keeps (%s)", kAgentKeptFile);
        }
    };

    // The interface's own font stays the first: everything but the conversation is drawn
    // with it. The second has the signs an agent writes with that the first lacks (arrows,
    // dashes, ticks, letters beyond Latin-1); without its file the conversation uses the first.
    ImGuiIO& io = ImGui::GetIO();
    io.Fonts->AddFontDefault();
    static const ImWchar kRanges[] = {0x0020, 0x024F, 0x0370, 0x03FF, 0x0400, 0x04FF, 0x2000, 0x206F, 0x20A0,
                                      0x20BF, 0x2100, 0x214F, 0x2190, 0x21FF, 0x2200, 0x22FF, 0x2300, 0x23FF,
                                      0x2500, 0x25FF, 0x2600, 0x26FF, 0x2700, 0x27BF, 0};
    std::vector<std::filesystem::path> places;
    // The font the player ships with: beside the game the editor packages, and in the sample
    // project of a checkout.
    const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
    if (!editorDir.empty())
    {
        places.push_back(
            editorDir.parent_path().parent_path() / "Game" / editorDir.filename() / "ui" / "fonts" / "DejaVuSans.ttf");
    }
    if (const std::filesystem::path engine = engineRepoRoot(); !engine.empty())
    {
        places.push_back(engine / "Content" / "ui" / "fonts" / "DejaVuSans.ttf");
    }
    for (const std::filesystem::path& place : places)
    {
        std::error_code ec;
        if (std::filesystem::is_regular_file(place, ec))
        {
            m_agentFont = io.Fonts->AddFontFromFileTTF(pathToUtf8(place).c_str(), 15.f, nullptr, kRanges);
            break;
        }
    }
}

std::string Editor::agentSelectionNote()
{
    std::string scene = pathToUtf8(m_scenePath.filename());
    if (scene.empty())
    {
        scene = "scene.json";
    }
    // By the beginning the client knows a note by when an agent tells a conversation again.
    std::string note = AgentClient::kNoteOpening;
    note += m_prefabEdit ? "a prefab is open for editing" : ("the open scene is " + scene);
    if (m_selected)
    {
        note += "; the selected node is " + nodePathOf(*m_selected) + ".";
    }
    else
    {
        note += "; no node is selected.";
    }
    return note;
}

std::vector<AgentClient::McpServer> Editor::agentMcpServers(std::string& note)
{
    note.clear();
    if (!m_mcp.listening())
    {
        note = "The editor's MCP server is off, so this session has none of the editor's tools.";
        return {};
    }
    const std::filesystem::path engine = engineRepoRoot();
    const std::filesystem::path sidecar = engine / "tools" / "mh_editor_mcp";
    std::error_code ec;
    if (engine.empty() || !std::filesystem::is_directory(sidecar, ec))
    {
        note = "This session has none of the editor's tools: tools/mh_editor_mcp of the engine's folder is not found.";
        return {};
    }
    const std::filesystem::path uv = AgentProcess::findProgram("uv");
    if (uv.empty())
    {
        note = "This session has none of the editor's tools: uv, which runs them, is not found in PATH.";
        return {};
    }
    // The same server the project's .mcp.json names, on the port this editor listens on. Its
    // program by its whole path, as it was found in the editor's PATH: an agent whose own
    // PATH is set in its settings may not have it there.
    AgentClient::McpServer server;
    server.name = kProjectMcpServerName;
    server.command = uv.u8string();
    server.arguments = {"run", "--directory", sidecar.generic_u8string(), "python", "-m", "mh_editor_mcp"};
    server.environment = {{"MH_EDITOR_HOST", "127.0.0.1"}, {"MH_EDITOR_PORT", std::to_string(m_mcp.port())}};
    return {server};
}

void Editor::drawAgentPanel()
{
    AgentPanelContext context;
    std::error_code ec;
    context.project = std::filesystem::absolute(mh::contentDir(), ec);
    context.selection = agentSelectionNote();
    context.textFont = m_agentFont;
    context.mcpServers = [this](std::string& note) { return agentMcpServers(note); };
    context.droppedFiles = std::move(m_droppedFiles);
    m_droppedFiles.clear();
    context.dropX = m_dropX;
    context.dropY = m_dropY;
    context.pickFile = [](std::filesystem::path& file) { return openAnyFileDialog(file); };
    context.openPath = [](const std::filesystem::path& path) { openNamedPath(path); };
    context.picture = [this](const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height) {
        return filePicture(file, texture, width, height);
    };
    context.pastePicture = [](std::filesystem::path& file) {
        file = pastedPictureFile();
        return !file.empty() && clipboardPictureToFile(file);
    };
    m_agentPanel.draw(context);
}
