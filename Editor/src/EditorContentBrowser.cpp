#include "Editor.h"

#include "NativeDialog.h"
#include "ProjectFileMove.h"

#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SceneManager.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <system_error>
#include <thread>
#include <unordered_map>

// The content browser: the project's folder as a tree, and the files of one folder with what
// each is, the images with their pictures. It reads the disk when it is opened, when a folder
// is chosen and on Refresh, and keeps what it read in between. A file is renamed, or moved to
// another folder, with the JSON files that name it rewritten (ProjectFileMove).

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
        {
            // The images the editor reads: a compressed copy is not one of them.
            const std::string extension = lowerAscii(mh::pathToUtf8(file->path().extension()));
            entry.picture = extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp";
            std::error_code dateError;
            const std::filesystem::file_time_type written = file->last_write_time(dateError);
            // The count is a 128-bit integer on macOS, which to_string does not take.
            entry.stamp = std::to_string(entry.size) + "|" +
                          (dateError ? std::string("0") : std::to_string(static_cast<long long>(written.time_since_epoch().count())));
        }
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

std::string Editor::contentMoveRefusal(const std::string& from, const std::string& to)
{
    if (m_prefabEdit)
    {
        return "prefab_edit_open: finish the prefab edit (Save or Close) first";
    }
    if (openSceneIsDirty())
    {
        return "scene_dirty: save the scene first. The files that name the file are rewritten on disk, and the scene is read again from its own";
    }
    if (puppetEditorChanged())
    {
        return "puppet_dirty: save the puppet that is being edited first, or close it. A puppet that names the file is rewritten on disk, and the editor reads it again";
    }
    const std::string refused = checkProjectFileMove(mh::contentDir(), from, to);
    return refused.empty() ? std::string() : "move_refused: " + refused;
}

bool Editor::moveContentFile(const std::string& from, const std::string& to, std::string& error, ProjectFileMove* done)
{
    // What was changed and not yet noted counts as a change.
    commitEditorHistory();
    error = contentMoveRefusal(from, to);
    if (!error.empty())
    {
        return false;
    }
    const std::filesystem::path root = mh::contentDir();
    // The open scene's own file may be the one that moves: it is read again under its new name.
    std::filesystem::path scenePath = scene().sourcePath();
    {
        std::error_code ec;
        const std::filesystem::path moving = root / mh::pathFromUtf8(from);
        if (!scenePath.empty() && std::filesystem::equivalent(scenePath, moving, ec) && !ec)
        {
            scenePath = root / mh::pathFromUtf8(to);
        }
    }
    // The UI document that is open may be another than the scene's own, which reading the
    // scene again puts in its place: it is opened again after, under its new name if it is
    // the file that moves. It has no changes to lose: with any, the move was refused above.
    std::filesystem::path uiPath = m_uiDocumentOpen ? m_uiDocumentPath : std::filesystem::path();
    {
        std::error_code ec;
        std::filesystem::path uiFile = uiPath;
        if (!uiFile.empty() && uiFile.is_relative())
        {
            uiFile = root / uiFile;
        }
        if (!uiFile.empty() && std::filesystem::equivalent(uiFile, root / mh::pathFromUtf8(from), ec) && !ec)
        {
            uiPath = root / mh::pathFromUtf8(to);
        }
    }
    const ProjectFileMove result = moveProjectFile(root, from, to);
    if (done)
    {
        *done = result;
    }
    if (!result.moved)
    {
        // Nothing was changed: there is nothing to read again.
        error = "move_refused: " + result.error;
        return false;
    }
    // What is on disk is what counts from here on, whether or not every name was written:
    // the library and the open scene are read again, and the view stays where it was.
    bool libraryRead = m_library.path().empty();
    for (int attempt = 0; attempt < 5 && !libraryRead; ++attempt)
    {
        // project.json was written a moment ago, and something may still have it open.
        if (attempt > 0)
        {
            std::this_thread::sleep_for(std::chrono::milliseconds(40));
        }
        libraryRead = m_library.load(m_library.path());
    }
    // The puppets among what changed, before the scene is read again with them.
    puppetsAfterMove(result.from, result.to, result.rewritten);
    // What the library says of its files changed: the prefabs the scene has by their file,
    // and the windows that show the project's own paths (its icons, its scenes, its splash).
    scene().clearPrefabCatalog();
    m_generalSettingsLoaded = false;
    m_splashSettingsLoaded = false;
    m_generalIcon = m_library.buildSettings().windowsIcon;
    m_generalWebIcon = m_library.buildSettings().webIcon;
    loadBuildGameForm();
    if (!scenePath.empty())
    {
        const mh::vector3 target = m_target;
        const float distance = m_distance;
        const float yaw = m_yaw;
        const float pitch = m_pitch;
        if (loadWorld3dScene(scenePath))
        {
            m_target = target;
            m_distance = distance;
            m_yaw = yaw;
            m_pitch = pitch;
            // The UI document that was open, when reading the scene put another in its place.
            std::error_code ec;
            const bool same = uiPath.empty() || (m_uiDocumentOpen && std::filesystem::equivalent(
                                                                         uiPath.is_relative() ? root / uiPath : uiPath,
                                                                         m_uiDocumentPath.is_relative() ? root / m_uiDocumentPath : m_uiDocumentPath, ec) &&
                                                 !ec);
            if (!same)
            {
                mh::ui::Document loaded;
                std::string uiError;
                // The engine takes the path as text of the system's own letters: a name with
                // a letter those do not have cannot be given to it, and is not opened again.
                std::string uiName;
                try
                {
                    uiName = uiPath.string();
                }
                catch (const std::exception&)
                {
                    setStatus("The UI document was moved, and cannot be opened under its new name", 6.0);
                }
                if (!uiName.empty() && mh::ui::loadDocument(uiName, loaded, uiError))
                {
                    teardownUiPreview();
                    m_uiDocument = std::move(loaded);
                    m_uiDocumentOpen = true;
                    m_uiDocumentPath = uiPath;
                    m_uiDocumentDiskDirty = false;
                    clearUiSelection();
                    markUiPreviewDirty();
                }
            }
            // The scene is as its file has it: what the history starts from, and what it is
            // compared with to say whether it has changes.
            resetEditorHistory();
            m_sceneBaselineRevision = m_historyCurrent.sceneRevision;
        }
    }
    m_selectedLibrary = -1;
    m_inspectAsset = false;
    m_contentSelected = result.ok ? result.to : std::string();
    m_contentStale = true;
    if (!result.ok)
    {
        error = "move_failed: " + result.error;
        return false;
    }
    if (!libraryRead)
    {
        error = "move_failed: the file was moved and the names rewritten, but project.json could not be read again: the editor still has the "
                "library as it was. Open the project again";
        return false;
    }
    return true;
}

bool Editor::moveContentFileSaying(const std::string& from, const std::string& to)
{
    std::string error;
    ProjectFileMove done;
    if (!moveContentFile(from, to, error, &done))
    {
        m_contentMoveError = error;
        setStatus(error, 6.0);
        return false;
    }
    std::string said = "Moved to " + to + ": " + std::to_string(done.references) + " names in " + std::to_string(done.rewritten.size()) + " files rewritten";
    if (!done.code.empty())
    {
        // The behaviours' sources are not changed: whoever wrote them has to.
        said += ". Still named in " + done.code.front() + (done.code.size() > 1 ? " and " + std::to_string(done.code.size() - 1) + " more" : std::string());
    }
    m_contentMoveError.clear();
    setStatus(said, 6.0);
    return true;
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
    ImGui::Checkbox("Pictures", &m_contentPictures);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Shows each image with its picture.");
    }
    ImGui::SameLine();
    ImGui::TextDisabled("%s", m_contentFolder.empty() ? "(project folder)" : m_contentFolder.c_str());
    if (m_contentStale)
    {
        refreshContentBrowser();
    }

    // A file dropped on a folder of the tree, and where.
    std::string droppedFile;
    std::string droppedOn;
    bool dropped = false;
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
        // A file dragged from the list onto a folder goes there. Done after the tree is drawn.
        const auto takesFile = [&](const std::string& folder) {
            if (ImGui::BeginDragDropTarget())
            {
                if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("MH_CONTENT_FILE"))
                {
                    droppedFile.assign(static_cast<const char*>(payload->Data), static_cast<std::size_t>(std::max(payload->DataSize - 1, 0)));
                    droppedOn = folder;
                    dropped = true;
                }
                ImGui::EndDragDropTarget();
            }
        };
        takesFile(std::string());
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
                    takesFile(folder);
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
    std::string rename;
    std::string moveTo;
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
            // An image has its picture before its name, and the row is as tall as the picture.
            constexpr float kPictureSide = 40.f;
            std::uint64_t picture = 0;
            int pictureWidth = 0;
            int pictureHeight = 0;
            const bool pictured = m_contentPictures && file.picture;
            if (pictured)
            {
                const float y = ImGui::GetCursorPosY();
                // Asked for only when the row is in view: a long folder reads what it shows.
                if (ImGui::IsRectVisible(ImVec2(kPictureSide, kPictureSide)) &&
                    contentThumbnail(file.relative, file.stamp, picture, pictureWidth, pictureHeight))
                {
                    const float scale = kPictureSide / static_cast<float>(std::max(pictureWidth, pictureHeight));
                    // The image's first row is its top, and the first row of the texture: drawn
                    // as it is, not turned over as a picture the renderer drew is.
                    ImGui::Image(
                        static_cast<ImTextureID>(picture), ImVec2(static_cast<float>(pictureWidth) * scale, static_cast<float>(pictureHeight) * scale),
                        ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
                }
                else
                {
                    ImGui::Dummy(ImVec2(kPictureSide, kPictureSide));
                }
                ImGui::SameLine(kPictureSide + 12.f);
                ImGui::SetCursorPosY(y);
            }
            if (ImGui::Selectable(
                    file.name.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_AllowDoubleClick,
                    ImVec2(0.f, pictured ? kPictureSide : 0.f)))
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
            if (picture != 0 && ImGui::IsItemHovered())
            {
                // The picture larger, and how large the image is not known here: the file's size is.
                ImGui::BeginTooltip();
                const float scale = 128.f / static_cast<float>(std::max(pictureWidth, pictureHeight));
                ImGui::Image(
                    static_cast<ImTextureID>(picture), ImVec2(static_cast<float>(pictureWidth) * scale, static_cast<float>(pictureHeight) * scale),
                    ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
                ImGui::EndTooltip();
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
            else if (!isPrefab && ImGui::BeginDragDropSource())
            {
                // Any other file: a folder of the tree takes it, and the file goes there.
                ImGui::SetDragDropPayload("MH_CONTENT_FILE", file.relative.c_str(), file.relative.size() + 1);
                ImGui::Text("Move %s", file.name.c_str());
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
                ImGui::Separator();
                if (ImGui::MenuItem("Rename..."))
                {
                    rename = file.relative;
                }
                if (ImGui::MenuItem("Move to..."))
                {
                    moveTo = file.relative;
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

    // Rename, and Move to: each a small window that asks, and does it when it is answered.
    if (!rename.empty())
    {
        m_contentRenaming = rename;
        m_contentMoveError.clear();
        const std::size_t slash = rename.find_last_of('/');
        // All of it, or cut between two characters: half of one is no name.
        std::string name = slash == std::string::npos ? rename : rename.substr(slash + 1);
        std::size_t fits = std::min(name.size(), sizeof(m_contentNewName) - 1);
        while (fits > 0 && fits < name.size() && (static_cast<unsigned char>(name[fits]) & 0xC0) == 0x80)
        {
            --fits;
        }
        name.resize(fits);
        std::snprintf(m_contentNewName, sizeof(m_contentNewName), "%s", name.c_str());
        ImGui::OpenPopup("Rename file");
    }
    if (!moveTo.empty())
    {
        m_contentMoving = moveTo;
        m_contentMoveError.clear();
        ImGui::OpenPopup("Move file");
    }
    std::string moveFrom;
    std::string moveInto;
    bool moveNow = false;
    if (ImGui::BeginPopupModal("Rename file", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::TextUnformatted(m_contentRenaming.c_str());
        ImGui::SetNextItemWidth(360.f);
        const bool entered = ImGui::InputText("New name", m_contentNewName, sizeof(m_contentNewName), ImGuiInputTextFlags_EnterReturnsTrue);
        ImGui::TextDisabled("The name keeps its extension. The JSON files of the project that name the file are\n"
                            "rewritten; the behaviours' sources are not.");
        if (!m_contentMoveError.empty())
        {
            ImGui::TextWrapped("%s", m_contentMoveError.c_str());
        }
        if (ImGui::Button("Rename") || entered)
        {
            const std::size_t slash = m_contentRenaming.find_last_of('/');
            const std::string into = (slash == std::string::npos ? std::string() : m_contentRenaming.substr(0, slash + 1)) + m_contentNewName;
            // Asked here, so that a name that is refused is said in this window, which stays;
            // done once the windows are drawn, as reading a scene again takes a frame of its own.
            m_contentMoveError = contentMoveRefusal(m_contentRenaming, into);
            if (m_contentMoveError.empty())
            {
                moveFrom = m_contentRenaming;
                moveInto = into;
                moveNow = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Cancel"))
        {
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    if (ImGui::BeginPopupModal("Move file", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
    {
        ImGui::Text("Move %s to:", m_contentMoving.c_str());
        const std::size_t slash = m_contentMoving.find_last_of('/');
        const std::string name = slash == std::string::npos ? m_contentMoving : m_contentMoving.substr(slash + 1);
        const std::string here = slash == std::string::npos ? std::string() : m_contentMoving.substr(0, slash);
        std::string chosen;
        bool choose = false;
        ImGui::BeginChild("##moveFolders", ImVec2(420.f, 260.f), true);
        if (!here.empty() && ImGui::Selectable("(project folder)"))
        {
            choose = true;
        }
        for (const std::string& folder : m_contentFolders)
        {
            // Not where it is, and not a folder whose files are not the project's content.
            if (folder == here || folder == "Source" || folder.rfind("Source/", 0) == 0 || folder == "Build" || folder.rfind("Build/", 0) == 0 ||
                folder == "Behaviours" || folder.rfind("Behaviours/", 0) == 0)
            {
                continue;
            }
            if (ImGui::Selectable(folder.c_str()))
            {
                chosen = folder;
                choose = true;
            }
        }
        ImGui::EndChild();
        if (!m_contentMoveError.empty())
        {
            ImGui::TextWrapped("%s", m_contentMoveError.c_str());
        }
        if (ImGui::Button("Cancel"))
        {
            ImGui::CloseCurrentPopup();
        }
        if (choose)
        {
            const std::string into = (chosen.empty() ? std::string() : chosen + "/") + name;
            m_contentMoveError = contentMoveRefusal(m_contentMoving, into);
            if (m_contentMoveError.empty())
            {
                moveFrom = m_contentMoving;
                moveInto = into;
                moveNow = true;
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
    ImGui::End();

    // A file dropped on a folder of the tree: into that folder, under its own name.
    if (dropped && !droppedFile.empty())
    {
        const std::size_t slash = droppedFile.find_last_of('/');
        const std::string name = slash == std::string::npos ? droppedFile : droppedFile.substr(slash + 1);
        const std::string here = slash == std::string::npos ? std::string() : droppedFile.substr(0, slash);
        if (here != droppedOn)
        {
            moveFrom = droppedFile;
            moveInto = (droppedOn.empty() ? std::string() : droppedOn + "/") + name;
            moveNow = true;
        }
    }
    // The move a window or a drop asked for, now that the windows are drawn.
    if (moveNow)
    {
        moveContentFileSaying(moveFrom, moveInto);
    }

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
