#pragma once

#include <cstddef>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

// The editor's start window: which project to open. The editor shows it before it reads any
// project, when none was named on its command line, so nothing of a project is touched and no
// port is taken until the user has chosen. This file depends on nothing of the editor's or
// the engine's: what it needs of them is given in a ProjectStartContext.

// A project the window offers.
struct ProjectStartEntry
{
    // The folder that holds project.json.
    std::filesystem::path folder;
    // What its row shows: the folder's name, and the one above it when the folder is the
    // Content of something ("MyGame/Content").
    std::string name;
    // The folder as text.
    std::string shown;
    // Empty for one of the user's recent projects; else the folder it was found in, as text.
    std::string foundIn;
    bool recent = false;
    // The port the editor's MCP server would listen on with it, and whether a program
    // listens there now. 0: not known.
    unsigned short port = 0;
    bool portTaken = false;
};

// What the editor tells the window, and what the window asks of it.
struct ProjectStartContext
{
    // The user's recent projects, the last one opened first.
    std::vector<std::filesystem::path> recent;
    // A project beside the editor, listed when it is one: the sample of a checkout. May be
    // empty.
    std::filesystem::path sample;
    // Where a new project is offered to be made, and where projects are looked for, while
    // there is no recent one.
    std::filesystem::path newProjectFolder;
    // The port the editor's MCP server would take with that project. Empty: no port is shown.
    std::function<unsigned short(const std::filesystem::path& project)> portOf;
    // Whether a program listens on a port now. Empty: none is said to be taken.
    std::function<bool(unsigned short port)> portTaken;
    // The system's dialog for a folder. Empty: no "Open Project..." button, and none beside
    // Location.
    std::function<bool(std::filesystem::path& folder)> pickFolder;
    // Makes a project of that name in that folder and gives the project's folder, or says
    // why not. Empty: no "New Project..." button.
    std::function<bool(const std::filesystem::path& parent, const std::string& name, std::filesystem::path& made, std::string& error)>
        createProject;
    // Takes a folder as the project the editor opens: the folder itself, or its Content
    // folder. False, with why, when it holds no project.
    std::function<bool(const std::filesystem::path& folder, std::string& error)> open;
};

// The folder a project is kept in beside others: the one above it, or the one above that
// when the project is the Content folder of something.
std::filesystem::path projectWorkFolder(const std::filesystem::path& project);

// What a project's row shows as its name.
std::string projectStartName(const std::filesystem::path& project);

// The projects of a folder: each folder in it that holds project.json and scene.json, or
// whose Content folder does. Folders whose name begins with a full stop are left out. By
// name, and no more than `most`.
std::vector<std::filesystem::path> projectsInFolder(const std::filesystem::path& folder, std::size_t most = 200);

// What the window offers: the recent projects in their order, then the sample and the
// projects found beside the recent ones (in newProjectFolder when there is none), each once.
std::vector<ProjectStartEntry> gatherProjectStart(const ProjectStartContext& context);

class ProjectStart
{
public:
    enum class Result
    {
        // The user has not chosen yet.
        None,
        // context.open took a project: opened() is the folder it was given.
        Opened,
        // The user asked to leave without one.
        Closed
    };

    // Reads the projects to offer and their ports. The first draw does it; call it again
    // when the list may have changed (the window is looked at again). What the user wrote
    // in the window stays.
    void gather(const ProjectStartContext& context);
    // Draws the window over the whole of the display, between ImGui::NewFrame and
    // ImGui::Render.
    Result draw(const ProjectStartContext& context);

    const std::vector<ProjectStartEntry>& entries() const { return m_entries; }
    const std::filesystem::path& opened() const { return m_opened; }
    // What went wrong with the last thing the user asked for, shown in the window.
    const std::string& error() const { return m_error; }

private:
    bool open(const ProjectStartContext& context, const std::filesystem::path& folder);
    bool create(const ProjectStartContext& context);
    bool shows(const ProjectStartEntry& entry) const;
    // The rows of one group, under its title. True when a row was chosen and opened.
    bool drawGroup(const ProjectStartContext& context, const char* title, const std::vector<std::size_t>& rows);

    std::vector<ProjectStartEntry> m_entries;
    bool m_gathered = false;
    std::filesystem::path m_opened;
    std::string m_error;
    char m_filter[128] = "";
    // The fields of a new project, shown under the list when asked for.
    bool m_form = false;
    bool m_formSet = false;
    char m_name[128] = "";
    char m_location[1024] = "";
};
