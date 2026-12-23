#include "Editor.h"

#include "NativeDialog.h"

#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <unordered_map>

// The content browser: the project's folder as a tree, and the files of one folder with what
// each is. It reads the disk when it is opened, when a folder is chosen and on Refresh, and
// keeps what it read in between.

namespace
{

std::string lowerAscii(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// Folders that hold what is built, not what is authored.
bool skippedFolder(const std::filesystem::path& folder, const std::filesystem::path& root)
{
    const std::string name = mh::pathToUtf8(folder.filename());
    if (name.empty() || name[0] == '.')
    {
        return true;
    }
    if (name == "behaviour-hot" || name == "__pycache__")
    {
        return true;
    }
    // Behaviours/build: the project's compiled code.
    std::error_code ec;
    const std::filesystem::path relative = std::filesystem::relative(folder, root, ec);
    return !ec && lowerAscii(relative.generic_string()) == "behaviours/build";
}

// What a .json holds: a UI document, a scene or plain data. A scene lists its assets before
// its nodes, and that list may be long, so the file is read on until one of the two names
// turns up. What was found is kept with the file's size and date, so a file is read again
// only when it has changed.
std::string kindOfJson(const std::filesystem::path& file)
{
    struct Known
    {
        std::uintmax_t size = 0;
        std::filesystem::file_time_type written{};
        std::string kind;
    };
    static std::unordered_map<std::string, Known> known;
    std::error_code ec;
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    const std::filesystem::file_time_type written = ec ? std::filesystem::file_time_type{} : std::filesystem::last_write_time(file, ec);
    const std::string key = mh::pathToUtf8(file);
    const bool dated = !ec;
    if (dated)
    {
        const auto found = known.find(key);
        if (found != known.end() && found->second.size == size && found->second.written == written)
        {
            return found->second.kind;
        }
    }
    std::string kind = "json";
    std::ifstream in(file, std::ios::binary);
    // The end of each piece is read again with the next, so a name cut in two is still found.
    const std::size_t piece = 65536;
    const std::size_t overlap = 16;
    std::string text;
    std::string block(piece, '\0');
    while (in && kind == "json")
    {
        in.read(block.data(), static_cast<std::streamsize>(block.size()));
        const std::streamsize got = in.gcount();
        if (got <= 0)
        {
            break;
        }
        text.append(block.data(), static_cast<std::size_t>(got));
        if (text.find("\"widgets\"") != std::string::npos)
        {
            kind = "ui";
        }
        else if (text.find("\"nodes\"") != std::string::npos)
        {
            kind = "scene";
        }
        if (text.size() > overlap)
        {
            text.erase(0, text.size() - overlap);
        }
    }
    if (dated)
    {
        if (known.size() > 8192)
        {
            known.clear();
        }
        known[key] = Known{size, written, kind};
    }
    return kind;
}

// What a file is, from its name and, for a .json, from what it holds.
std::string kindOfFile(const std::filesystem::path& file)
{
    const std::string extension = lowerAscii(mh::pathToUtf8(file.extension()));
    if (extension == ".mhmesh" || extension == ".mhvmesh")
    {
        return "mesh";
    }
    if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".dds" ||
        extension == ".hdr" || extension == ".bmp")
    {
        return "image";
    }
    if (extension == ".wav" || extension == ".ogg")
    {
        return "audio";
    }
    if (extension == ".mpg")
    {
        return "video";
    }
    if (extension == ".mhpuppet")
    {
        return "puppet";
    }
    if (extension == ".mhclip")
    {
        return "clip";
    }
    if (extension == ".fnt" || extension == ".ttf" || extension == ".otf")
    {
        return "font";
    }
    if (extension == ".cpp" || extension == ".h" || extension == ".cmake")
    {
        return "code";
    }
    if (extension == ".fbx" || extension == ".glb" || extension == ".gltf" || extension == ".obj" || extension == ".blend" ||
        extension == ".psd")
    {
        return "source";
    }
    if (extension == ".json")
    {
        return kindOfJson(file);
    }
    return extension.empty() ? std::string("file") : extension.substr(1);
}

std::string sizeText(std::uintmax_t bytes)
{
    char text[32];
    if (bytes < 1024)
    {
        std::snprintf(text, sizeof(text), "%llu B", static_cast<unsigned long long>(bytes));
    }
    else if (bytes < 1024 * 1024)
    {
        std::snprintf(text, sizeof(text), "%.1f KB", static_cast<double>(bytes) / 1024.0);
    }
    else
    {
        std::snprintf(text, sizeof(text), "%.1f MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
    }
    return text;
}

} // namespace

void Editor::refreshContentBrowser()
{
    m_contentStale = false;
    m_contentFolders.clear();
    m_contentFiles.clear();
    const std::filesystem::path root = mh::contentDir();
    std::error_code ec;
    if (!std::filesystem::is_directory(root, ec))
    {
        return;
    }
    // Every folder, for the tree. A project has hundreds, not millions: the walk stops at 4000.
    std::filesystem::recursive_directory_iterator it(root, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end && m_contentFolders.size() < 4000; it.increment(ec))
    {
        if (!it->is_directory(ec))
        {
            continue;
        }
        if (skippedFolder(it->path(), root))
        {
            it.disable_recursion_pending();
            continue;
        }
        const std::filesystem::path relative = std::filesystem::relative(it->path(), root, ec);
        if (!ec)
        {
            m_contentFolders.push_back(relative.generic_string());
        }
    }
    std::sort(m_contentFolders.begin(), m_contentFolders.end(), [](const std::string& a, const std::string& b) {
        return lowerAscii(a) < lowerAscii(b);
    });
    if (!m_contentFolder.empty() &&
        std::find(m_contentFolders.begin(), m_contentFolders.end(), m_contentFolder) == m_contentFolders.end())
    {
        m_contentFolder.clear();
    }

    // The files of the folder chosen, and which of them the project's library holds.
    const std::filesystem::path folder = m_contentFolder.empty() ? root : root / mh::pathFromUtf8(m_contentFolder);
    ec.clear();
    for (std::filesystem::directory_iterator file(folder, std::filesystem::directory_options::skip_permission_denied, ec), last;
         !ec && file != last && m_contentFiles.size() < 4000;
         file.increment(ec))
    {
        std::error_code fileError;
        if (!file->is_regular_file(fileError))
        {
            continue;
        }
        ContentFile entry;
        entry.name = mh::pathToUtf8(file->path().filename());
        if (entry.name.empty() || entry.name[0] == '.')
        {
            continue;
        }
        entry.relative = m_contentFolder.empty() ? entry.name : m_contentFolder + "/" + entry.name;
        entry.size = file->file_size(fileError);
        entry.kind = kindOfFile(file->path());
        const std::string key = lowerAscii(entry.relative);
        for (std::size_t i = 0; i < m_library.assets().size(); ++i)
        {
            const LibraryAsset& asset = m_library.assets()[i];
            std::string assetFile = lowerAscii(asset.file);
            std::replace(assetFile.begin(), assetFile.end(), '\\', '/');
            if (!assetFile.empty() && assetFile == key)
            {
                entry.libraryId = asset.id;
                entry.kind = asset.type;
                break;
            }
        }
        m_contentFiles.push_back(std::move(entry));
    }
    std::sort(m_contentFiles.begin(), m_contentFiles.end(), [](const ContentFile& a, const ContentFile& b) {
        return lowerAscii(a.name) < lowerAscii(b.name);
    });
}

int Editor::contentLibraryIndex(const std::string& id) const
{
    for (std::size_t i = 0; !id.empty() && i < m_library.assets().size(); ++i)
    {
        if (m_library.assets()[i].id == id)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void Editor::openScenePath(const std::filesystem::path& path)
{
    if (m_prefabEdit)
    {
        setStatus("Finish prefab edit (Save or Close) before Open Scene", 3.0);
        return;
    }
    mh::SceneKind kind = mh::SceneKind::World3d;
    std::string error;
    if (!mh::peekSceneKind(path, kind, error))
    {
        setStatus("Open Scene failed: " + error, 5.0);
        return;
    }
    if (kind == mh::SceneKind::Ui)
    {
        setStatus("A UI scene is opened with File, Open Scene", 4.0);
        return;
    }
    if (!loadWorld3dScene(path))
    {
        setStatus("Open Scene failed: " + path.filename().string(), 5.0);
        return;
    }
    setStatus("Opened " + path.filename().string(), 3.0);
}

void Editor::drawContentBrowser()
{
    if (!m_showContentBrowser)
    {
        return;
    }
    if (!ImGui::Begin("Content Browser", &m_showContentBrowser))
    {
        ImGui::End();
        return;
    }
    // Another project, or the first time: read again.
    const std::string rootNow = mh::pathToUtf8(mh::contentDir());
    if (rootNow != m_contentRoot)
    {
        m_contentRoot = rootNow;
        m_contentFolder.clear();
        m_contentSelected.clear();
        m_contentStale = true;
    }
    if (ImGui::IsWindowAppearing())
    {
        m_contentStale = true;
    }
    if (ImGui::Button("Refresh"))
    {
        m_contentStale = true;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Reads the project's folder again. It is read when this window opens and when a folder is chosen.");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(200.f);
    ImGui::InputTextWithHint("##contentFilter", "Filter by name...", m_contentFilter, sizeof(m_contentFilter));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", m_contentFolder.empty() ? "(project folder)" : m_contentFolder.c_str());
    if (m_contentStale)
    {
        refreshContentBrowser();
    }

    const float treeWidth = std::max(160.f, ImGui::GetContentRegionAvail().x * 0.28f);
    ImGui::BeginChild("##contentTree", ImVec2(treeWidth, 0.f), true);
    {
        ImGuiTreeNodeFlags rootFlags = ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
        if (m_contentFolder.empty())
        {
            rootFlags |= ImGuiTreeNodeFlags_Selected;
        }
        const bool rootOpen = ImGui::TreeNodeEx("##contentRoot", rootFlags, "%s", mh::pathToUtf8(mh::contentDir().filename()).c_str());
        if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
        {
            m_contentFolder.clear();
            m_contentStale = true;
        }
        if (rootOpen)
        {
            // The folders are in order, so the children of one follow it: each is drawn under
            // the folder whose path it starts with.
            const std::function<void(const std::string&)> drawChildren = [&](const std::string& parent) {
                for (const std::string& folder : m_contentFolders)
                {
                    const std::size_t slash = folder.find_last_of('/');
                    const std::string under = slash == std::string::npos ? std::string() : folder.substr(0, slash);
                    if (under != parent)
                    {
                        continue;
                    }
                    bool hasChildren = false;
                    const std::string prefix = folder + "/";
                    for (const std::string& other : m_contentFolders)
                    {
                        if (other.compare(0, prefix.size(), prefix) == 0)
                        {
                            hasChildren = true;
                            break;
                        }
                    }
                    ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
                    if (!hasChildren)
                    {
                        flags |= ImGuiTreeNodeFlags_Leaf;
                    }
                    if (folder == m_contentFolder)
                    {
                        flags |= ImGuiTreeNodeFlags_Selected;
                    }
                    const std::string name = slash == std::string::npos ? folder : folder.substr(slash + 1);
                    ImGui::PushID(folder.c_str());
                    const bool open = ImGui::TreeNodeEx("##folder", flags, "%s", name.c_str());
                    if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
                    {
                        m_contentFolder = folder;
                        m_contentStale = true;
                    }
                    if (open)
                    {
                        drawChildren(folder);
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
            };
            drawChildren(std::string());
            ImGui::TreePop();
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();

    ImGui::BeginChild("##contentFiles", ImVec2(0.f, 0.f), true);
    const std::string filter = lowerAscii(m_contentFilter);
    // What a click asks for is done after the list is drawn: opening a scene or reading the
    // folder again changes the list being walked.
    std::string openScene;
    std::string openOutside;
    std::string reveal;
    // By id: the library is looked up when the click is acted on, as it is by then.
    std::string instantiate;
    std::string editPrefab;
    if (ImGui::BeginTable("##contentTable", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_Resizable | ImGuiTableFlags_ScrollY))
    {
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Kind", ImGuiTableColumnFlags_WidthFixed, 90.f);
        ImGui::TableSetupColumn("Size", ImGuiTableColumnFlags_WidthFixed, 80.f);
        ImGui::TableHeadersRow();
        int row = 0;
        for (const ContentFile& file : m_contentFiles)
        {
            if (!filter.empty() && lowerAscii(file.name).find(filter) == std::string::npos)
            {
                continue;
            }
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            ImGui::PushID(row++);
            const bool selected = file.relative == m_contentSelected;
            if (ImGui::Selectable(
                    file.name.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick))
            {
                m_contentSelected = file.relative;
                const int index = contentLibraryIndex(file.libraryId);
                if (index >= 0)
                {
                    // The inspector shows the library's asset, as a click in the Asset Library does.
                    clearUiSelection();
                    m_selectedLibrary = index;
                    m_inspectAsset = true;
                }
            }
            const bool isPrefab = file.kind == "prefab" && !file.libraryId.empty();
            if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            {
                if (isPrefab)
                {
                    instantiate = file.libraryId;
                }
                else if (file.kind == "scene")
                {
                    openScene = file.relative;
                }
                else
                {
                    openOutside = file.relative;
                }
            }
            if (isPrefab && ImGui::BeginDragDropSource())
            {
                // The same payload as the Prefabs panel: the viewport and the hierarchy take it,
                // and look the id up in the library when it is dropped.
                const std::string& id = file.libraryId;
                ImGui::SetDragDropPayload("MH_PREFAB", id.c_str(), id.size() + 1);
                ImGui::TextUnformatted(file.name.c_str());
                ImGui::EndDragDropSource();
            }
            if (ImGui::BeginPopupContextItem("##contentFileMenu"))
            {
                m_contentSelected = file.relative;
                if (file.kind == "scene" && ImGui::MenuItem("Open scene"))
                {
                    openScene = file.relative;
                }
                if (isPrefab && ImGui::MenuItem("Add to scene"))
                {
                    instantiate = file.libraryId;
                }
                if (isPrefab && ImGui::MenuItem("Edit prefab"))
                {
                    editPrefab = file.libraryId;
                }
                if (ImGui::MenuItem("Open with its program"))
                {
                    openOutside = file.relative;
                }
                if (ImGui::MenuItem("Reveal in file manager"))
                {
                    reveal = file.relative;
                }
                if (ImGui::MenuItem("Copy path"))
                {
                    ImGui::SetClipboardText(file.relative.c_str());
                }
                ImGui::EndPopup();
            }
            ImGui::TableSetColumnIndex(1);
            ImGui::TextUnformatted(file.kind.c_str());
            ImGui::TableSetColumnIndex(2);
            ImGui::TextUnformatted(sizeText(file.size).c_str());
            ImGui::PopID();
        }
        ImGui::EndTable();
    }
    if (m_contentFiles.empty())
    {
        ImGui::TextDisabled("No files in this folder.");
    }
    ImGui::EndChild();
    ImGui::End();

    const std::filesystem::path root = mh::contentDir();
    if (!openScene.empty())
    {
        openScenePath(root / mh::pathFromUtf8(openScene));
    }
    if (!openOutside.empty() && !openPathInDefaultApp(root / mh::pathFromUtf8(openOutside)))
    {
        setStatus("Could not open " + openOutside, 4.0);
    }
    if (!reveal.empty())
    {
        revealPathInFileManager(root / mh::pathFromUtf8(reveal));
    }
    // The asset is looked for now: one deleted or renamed since the folder was read is not
    // there, and the list is read again.
    const auto prefabNow = [this](const std::string& id) {
        const int index = contentLibraryIndex(id);
        if (index >= 0 && m_library.assets()[static_cast<std::size_t>(index)].type == "prefab")
        {
            return index;
        }
        setStatus("'" + id + "' is no longer a prefab of the project", 4.0);
        m_contentStale = true;
        return -1;
    };
    if (!instantiate.empty() && !m_prefabEdit)
    {
        const int index = prefabNow(instantiate);
        if (index >= 0)
        {
            m_selectedLibrary = index;
            m_inspectAsset = false;
            addLibraryAssetToScene();
        }
    }
    if (!editPrefab.empty())
    {
        const int index = prefabNow(editPrefab);
        if (index >= 0)
        {
            m_selectedLibrary = index;
            beginPrefabEdit();
        }
    }
}
