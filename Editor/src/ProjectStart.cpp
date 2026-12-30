#include "ProjectStart.h"

#include <imgui.h>

#include <algorithm>
#include <cstring>
#include <map>
#include <set>
#include <system_error>
#include <utility>

namespace
{

const ImVec4 kDim(0.62f, 0.62f, 0.66f, 1.f);
const ImVec4 kBad(0.93f, 0.45f, 0.42f, 1.f);
const ImVec4 kWarn(0.93f, 0.76f, 0.38f, 1.f);

std::string lowered(std::string text)
{
    for (char& letter : text)
    {
        if (letter >= 'A' && letter <= 'Z')
        {
            letter = static_cast<char>(letter - 'A' + 'a');
        }
    }
    return text;
}

std::string trimmed(const std::string& text)
{
    const char* blanks = " \t\r\n";
    const std::size_t first = text.find_first_not_of(blanks);
    if (first == std::string::npos)
    {
        return {};
    }
    return text.substr(first, text.find_last_not_of(blanks) - first + 1);
}

// A folder as it is whether or not it was written with a separator at its end.
std::filesystem::path tidy(const std::filesystem::path& folder)
{
    std::filesystem::path tidied = folder.lexically_normal();
    if (!tidied.has_filename() && tidied.has_parent_path() && tidied != tidied.root_path())
    {
        tidied = tidied.parent_path();
    }
    return tidied;
}

// One key for a folder however it is written. The case of its letters does not tell two
// folders apart on the systems whose disks do not either.
std::string folderKey(const std::filesystem::path& folder)
{
    std::string key = tidy(folder).generic_u8string();
#if defined(_WIN32) || defined(__APPLE__)
    key = lowered(key);
#endif
    return key;
}

bool isFile(const std::filesystem::path& file)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(file, ec) && !ec;
}

bool holdsProject(const std::filesystem::path& folder)
{
    return isFile(folder / "project.json") && isFile(folder / "scene.json");
}

// What the user wrote as a folder or a name. False when it is not text a path is made of.
bool pathFromText(const std::string& text, std::filesystem::path& path)
{
    try
    {
        path = std::filesystem::u8path(text);
        return true;
    }
    catch (const std::exception&)
    {
        path.clear();
        return false;
    }
}

void setText(char* field, std::size_t size, const std::string& text)
{
    const std::size_t count = std::min(text.size(), size - 1);
    std::memcpy(field, text.data(), count);
    field[count] = '\0';
}

// A text for a width: itself when it fits, else its end after three full stops. What tells
// one folder from another is at its end.
std::string fitted(const std::string& text, float width)
{
    if (ImGui::CalcTextSize(text.c_str()).x <= width)
    {
        return text;
    }
    const float dots = ImGui::CalcTextSize("...").x;
    // Where the kept end begins: at a letter's first byte, and no later than it has to.
    const auto letterAt = [&](std::size_t at) {
        while (at < text.size() && (static_cast<unsigned char>(text[at]) & 0xC0) == 0x80)
        {
            ++at;
        }
        return at;
    };
    std::size_t low = 0;
    std::size_t high = text.size();
    while (low < high)
    {
        const std::size_t middle = (low + high) / 2;
        if (dots + ImGui::CalcTextSize(text.c_str() + letterAt(middle)).x <= width)
        {
            high = middle;
        }
        else
        {
            low = middle + 1;
        }
    }
    return "..." + text.substr(letterAt(low));
}

} // namespace

std::filesystem::path projectWorkFolder(const std::filesystem::path& project)
{
    const std::filesystem::path folder = tidy(project);
    std::filesystem::path above = folder.parent_path();
    if (lowered(folder.filename().u8string()) == "content")
    {
        above = above.parent_path();
    }
    return above;
}

std::string projectStartName(const std::filesystem::path& project)
{
    const std::filesystem::path folder = tidy(project);
    std::string name = folder.filename().u8string();
    if (lowered(name) == "content")
    {
        const std::string above = folder.parent_path().filename().u8string();
        if (!above.empty())
        {
            name = above + "/" + name;
        }
    }
    return name.empty() ? folder.u8string() : name;
}

std::vector<std::filesystem::path> projectsInFolder(const std::filesystem::path& folder, std::size_t most)
{
    std::vector<std::filesystem::path> found;
    std::error_code ec;
    std::filesystem::directory_iterator entry(folder, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::directory_iterator end;
    for (; !ec && entry != end; entry.increment(ec))
    {
        std::error_code kindError;
        if (!entry->is_directory(kindError) || kindError)
        {
            continue;
        }
        const std::filesystem::path child = entry->path();
        const std::string name = child.filename().u8string();
        if (name.empty() || name[0] == '.')
        {
            continue;
        }
        if (holdsProject(child))
        {
            found.push_back(child);
        }
        else if (holdsProject(child / "Content"))
        {
            found.push_back(child / "Content");
        }
    }
    std::sort(found.begin(), found.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
        return lowered(projectStartName(a)) < lowered(projectStartName(b));
    });
    if (found.size() > most)
    {
        found.resize(most);
    }
    return found;
}

std::vector<ProjectStartEntry> gatherProjectStart(const ProjectStartContext& context)
{
    std::vector<ProjectStartEntry> entries;
    std::set<std::string> listed;
    // A port is asked about once, however many projects have it.
    std::map<unsigned short, bool> taken;
    const auto add = [&](const std::filesystem::path& given, bool recent, const std::filesystem::path& foundIn) {
        const std::filesystem::path folder = tidy(given);
        if (folder.empty() || !listed.insert(folderKey(folder)).second)
        {
            return;
        }
        ProjectStartEntry entry;
        entry.folder = folder;
        entry.name = projectStartName(folder);
        entry.shown = folder.u8string();
        entry.recent = recent;
        entry.foundIn = recent ? std::string() : foundIn.u8string();
        if (context.portOf)
        {
            entry.port = context.portOf(folder);
            if (entry.port != 0 && context.portTaken)
            {
                auto known = taken.find(entry.port);
                if (known == taken.end())
                {
                    known = taken.emplace(entry.port, context.portTaken(entry.port)).first;
                }
                entry.portTaken = known->second;
            }
        }
        entries.push_back(std::move(entry));
    };

    for (const std::filesystem::path& project : context.recent)
    {
        add(project, true, {});
    }
    if (!context.sample.empty() && holdsProject(context.sample))
    {
        add(context.sample, false, projectWorkFolder(context.sample));
    }
    std::vector<std::filesystem::path> folders;
    std::set<std::string> lookedIn;
    for (const std::filesystem::path& project : context.recent)
    {
        const std::filesystem::path folder = projectWorkFolder(project);
        if (!folder.empty() && lookedIn.insert(folderKey(folder)).second)
        {
            folders.push_back(folder);
        }
    }
    if (context.recent.empty() && !context.newProjectFolder.empty())
    {
        folders.push_back(tidy(context.newProjectFolder));
    }
    for (const std::filesystem::path& folder : folders)
    {
        for (const std::filesystem::path& project : projectsInFolder(folder))
        {
            add(project, false, folder);
        }
    }
    return entries;
}

void ProjectStart::gather(const ProjectStartContext& context)
{
    m_entries = gatherProjectStart(context);
    m_gathered = true;
    if (m_formSet)
    {
        return;
    }
    // What a new project is offered as: beside the last project, under a name no folder
    // there has. With nothing to open, the fields are shown at once.
    m_formSet = true;
    const std::filesystem::path location =
        context.recent.empty() ? tidy(context.newProjectFolder) : projectWorkFolder(context.recent.front());
    setText(m_location, sizeof(m_location), location.u8string());
    const std::string base = m_entries.empty() ? "FirstProject" : "NewProject";
    std::string name = base;
    std::error_code ec;
    for (int number = 2; number < 100 && std::filesystem::exists(location / name, ec); ++number)
    {
        name = base + std::to_string(number);
    }
    setText(m_name, sizeof(m_name), name);
    m_form = m_entries.empty() && static_cast<bool>(context.createProject);
}

bool ProjectStart::open(const ProjectStartContext& context, const std::filesystem::path& folder)
{
    m_error.clear();
    std::string error;
    if (!context.open || !context.open(folder, error))
    {
        m_error = error.empty() ? "That folder could not be opened as a project." : error;
        return false;
    }
    m_opened = folder;
    return true;
}

bool ProjectStart::create(const ProjectStartContext& context)
{
    m_error.clear();
    const std::string name = trimmed(m_name);
    const std::string location = trimmed(m_location);
    if (name.empty())
    {
        m_error = "A new project needs a name.";
        return false;
    }
    std::filesystem::path parent;
    if (location.empty() || !pathFromText(location, parent))
    {
        m_error = "A new project needs a folder to be made in.";
        return false;
    }
    if (!context.createProject)
    {
        return false;
    }
    std::filesystem::path made;
    std::string error;
    if (!context.createProject(parent, name, made, error))
    {
        m_error = error.empty() ? "The project could not be made." : error;
        return false;
    }
    if (open(context, made))
    {
        return true;
    }
    // Made and not opened: it is there to be chosen.
    const std::string why = m_error;
    gather(context);
    m_error = why;
    return false;
}

bool ProjectStart::shows(const ProjectStartEntry& entry) const
{
    const std::string wanted = lowered(trimmed(m_filter));
    return wanted.empty() || lowered(entry.name).find(wanted) != std::string::npos ||
           lowered(entry.shown).find(wanted) != std::string::npos;
}

bool ProjectStart::drawGroup(const ProjectStartContext& context, const char* title, const std::vector<std::size_t>& rows)
{
    bool opened = false;
    // The title is a folder, but for the recent ones: shortened from its beginning to fit
    // between the two ends of the line it is written on.
    const std::string whole = title;
    const bool ofFolder = whole.compare(0, 3, "In ") == 0;
    const float room = ImGui::GetContentRegionAvail().x - 64.f - (ofFolder ? ImGui::CalcTextSize("In ").x : 0.f);
    ImGui::SeparatorText(ofFolder ? ("In " + fitted(whole.substr(3), room)).c_str() : title);
    const float portWidth = ImGui::CalcTextSize("port 65535 in use").x;
    ImGui::PushID(title);
    if (ImGui::BeginTable("rows", 3, ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_PadOuterX))
    {
        ImGui::TableSetupColumn("Project", ImGuiTableColumnFlags_WidthStretch, 0.34f);
        ImGui::TableSetupColumn("Folder", ImGuiTableColumnFlags_WidthStretch, 0.66f);
        ImGui::TableSetupColumn("Port", ImGuiTableColumnFlags_WidthFixed, portWidth);
        for (const std::size_t index : rows)
        {
            const ProjectStartEntry& entry = m_entries[index];
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            const std::string label = entry.name + "##" + entry.shown;
            const bool pressed = ImGui::Selectable(label.c_str(), false, ImGuiSelectableFlags_SpanAllColumns);
            if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
            {
                ImGui::BeginTooltip();
                ImGui::TextUnformatted(entry.shown.c_str());
                if (entry.portTaken)
                {
                    ImGui::TextColored(
                        kWarn, "A program listens on port %u already: an editor with this project open, or with another\n"
                               "project of the same port. An editor opened on it would not have its MCP server listening.",
                        static_cast<unsigned>(entry.port));
                }
                ImGui::EndTooltip();
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::TextColored(kDim, "%s", fitted(entry.shown, ImGui::GetContentRegionAvail().x).c_str());
            ImGui::TableSetColumnIndex(2);
            if (entry.port != 0)
            {
                if (entry.portTaken)
                {
                    ImGui::TextColored(kWarn, "port %u in use", static_cast<unsigned>(entry.port));
                }
                else
                {
                    ImGui::TextColored(kDim, "port %u", static_cast<unsigned>(entry.port));
                }
            }
            if (pressed)
            {
                // The entry is read before this: opening may read the list anew.
                const std::filesystem::path folder = entry.folder;
                opened = open(context, folder) || opened;
                if (opened)
                {
                    break;
                }
            }
        }
        ImGui::EndTable();
    }
    ImGui::PopID();
    return opened;
}

ProjectStart::Result ProjectStart::draw(const ProjectStartContext& context)
{
    if (!m_gathered)
    {
        gather(context);
    }
    Result result = Result::None;
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos, ImGuiCond_Always);
    ImGui::SetNextWindowSize(viewport->Size, ImGuiCond_Always);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(16.f, 14.f));
    // Nothing shows through: the window is all there is on what it is drawn to.
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.10f, 0.10f, 0.12f, 1.f));
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                                   ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings |
                                   ImGuiWindowFlags_NoBringToFrontOnFocus | ImGuiWindowFlags_NoScrollbar |
                                   ImGuiWindowFlags_NoScrollWithMouse;
    const bool shown = ImGui::Begin("Start", nullptr, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar(3);
    if (shown)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("Open a project");
        ImGui::SameLine();
        const float filterWidth = std::min(260.f, ImGui::GetContentRegionAvail().x);
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - filterWidth));
        ImGui::SetNextItemWidth(filterWidth);
        ImGui::InputTextWithHint("##filter", "Filter by name or folder", m_filter, sizeof(m_filter));

        // What is under the list keeps its place: what went wrong, the fields of a new
        // project and the buttons.
        float under = ImGui::GetFrameHeightWithSpacing();
        if (m_form)
        {
            under += ImGui::GetFrameHeightWithSpacing() * 2.f;
        }
        if (!m_error.empty())
        {
            under += ImGui::CalcTextSize(m_error.c_str(), nullptr, false, ImGui::GetContentRegionAvail().x).y + style.ItemSpacing.y;
        }
        if (ImGui::BeginChild("projects", ImVec2(0.f, -under), ImGuiChildFlags_Borders))
        {
            std::vector<std::size_t> recent;
            std::vector<std::pair<std::string, std::vector<std::size_t>>> groups;
            for (std::size_t index = 0; index < m_entries.size(); ++index)
            {
                const ProjectStartEntry& entry = m_entries[index];
                if (!shows(entry))
                {
                    continue;
                }
                if (entry.recent)
                {
                    recent.push_back(index);
                    continue;
                }
                auto group = std::find_if(groups.begin(), groups.end(), [&](const auto& one) { return one.first == entry.foundIn; });
                if (group == groups.end())
                {
                    groups.emplace_back(entry.foundIn, std::vector<std::size_t>());
                    group = groups.end() - 1;
                }
                group->second.push_back(index);
            }
            bool opened = false;
            if (!recent.empty())
            {
                opened = drawGroup(context, "Recent", recent);
            }
            for (std::size_t group = 0; group < groups.size() && !opened; ++group)
            {
                opened = drawGroup(context, ("In " + groups[group].first).c_str(), groups[group].second);
            }
            if (recent.empty() && groups.empty())
            {
                ImGui::TextColored(
                    kDim, "%s",
                    m_entries.empty() ? "No project yet: make one, or open the folder of one." : "No project matches the filter.");
            }
            if (opened)
            {
                result = Result::Opened;
            }
        }
        ImGui::EndChild();

        if (!m_error.empty())
        {
            ImGui::PushTextWrapPos(0.f);
            ImGui::TextColored(kBad, "%s", m_error.c_str());
            ImGui::PopTextWrapPos();
        }

        if (m_form)
        {
            ImGui::AlignTextToFramePadding();
            ImGui::TextUnformatted("Name");
            ImGui::SameLine();
            ImGui::SetNextItemWidth(200.f);
            bool make = ImGui::InputText("##name", m_name, sizeof(m_name), ImGuiInputTextFlags_EnterReturnsTrue);
            ImGui::SameLine();
            ImGui::TextUnformatted("Location");
            ImGui::SameLine();
            const float browse =
                context.pickFolder ? ImGui::CalcTextSize("...").x + style.FramePadding.x * 2.f + style.ItemSpacing.x : 0.f;
            ImGui::SetNextItemWidth(std::max(120.f, ImGui::GetContentRegionAvail().x - browse));
            make = ImGui::InputText("##location", m_location, sizeof(m_location), ImGuiInputTextFlags_EnterReturnsTrue) || make;
            if (context.pickFolder)
            {
                ImGui::SameLine();
                if (ImGui::Button("...##location"))
                {
                    std::filesystem::path folder;
                    if (context.pickFolder(folder))
                    {
                        setText(m_location, sizeof(m_location), folder.u8string());
                    }
                }
            }
            if (ImGui::Button("Create"))
            {
                make = true;
            }
            ImGui::SameLine();
            if (ImGui::Button("Cancel"))
            {
                m_form = false;
                m_error.clear();
            }
            std::filesystem::path parent;
            std::filesystem::path named;
            if (pathFromText(trimmed(m_location), parent) && pathFromText(trimmed(m_name), named) && !parent.empty() && !named.empty())
            {
                ImGui::SameLine();
                const float room = ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize("Makes ").x;
                ImGui::TextColored(kDim, "Makes %s", fitted((parent / named).u8string(), room).c_str());
            }
            if (make && create(context))
            {
                result = Result::Opened;
            }
        }

        if (context.createProject)
        {
            if (ImGui::Button("New Project..."))
            {
                m_form = !m_form;
                m_error.clear();
            }
            ImGui::SameLine();
        }
        if (context.pickFolder)
        {
            if (ImGui::Button("Open Project..."))
            {
                std::filesystem::path folder;
                if (context.pickFolder(folder) && open(context, folder))
                {
                    result = Result::Opened;
                }
            }
            ImGui::SameLine();
        }
        if (ImGui::Button("Refresh"))
        {
            gather(context);
            m_error.clear();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort))
        {
            ImGui::SetTooltip("Reads the folders and the ports again.");
        }
        ImGui::SameLine();
        const float quitWidth = ImGui::CalcTextSize("Quit").x + style.FramePadding.x * 2.f;
        ImGui::SetCursorPosX(ImGui::GetCursorPosX() + std::max(0.f, ImGui::GetContentRegionAvail().x - quitWidth));
        if (ImGui::Button("Quit"))
        {
            result = Result::Closed;
        }
    }
    ImGui::End();
    return result;
}
