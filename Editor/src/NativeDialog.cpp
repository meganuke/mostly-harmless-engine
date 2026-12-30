#include "NativeDialog.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <commdlg.h>
#include <objbase.h>
#include <shobjidl.h>
#include <shellapi.h>
#endif

#if defined(__linux__) || defined(__APPLE__)
#include <fcntl.h>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace
{

// Runs a program and waits for it. What it prints is the answer. The exit code is 127 when the
// program is not installed.
int runForOutput(const std::vector<std::string>& arguments, std::string& output)
{
    output.clear();
    int ends[2];
    if (pipe(ends) != 0)
    {
        return -1;
    }
    const pid_t child = fork();
    if (child < 0)
    {
        close(ends[0]);
        close(ends[1]);
        return -1;
    }
    if (child == 0)
    {
        close(ends[0]);
        dup2(ends[1], STDOUT_FILENO);
        const int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0)
        {
            dup2(nul, STDERR_FILENO);
        }
        std::vector<char*> argv;
        for (const std::string& argument : arguments)
        {
            argv.push_back(const_cast<char*>(argument.c_str()));
        }
        argv.push_back(nullptr);
        execvp(argv[0], argv.data());
        _exit(127);
    }
    close(ends[1]);
    char chunk[1024];
    for (;;)
    {
        const ssize_t got = read(ends[0], chunk, sizeof(chunk));
        if (got <= 0)
        {
            break;
        }
        output.append(chunk, static_cast<std::size_t>(got));
    }
    close(ends[0]);
    int status = 0;
    waitpid(child, &status, 0);
    while (!output.empty() && (output.back() == '\n' || output.back() == '\r'))
    {
        output.pop_back();
    }
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

// Starts a program and does not wait for it: it is the desktop's, and outlives the call.
bool startDetached(const std::vector<std::string>& arguments)
{
    const pid_t child = fork();
    if (child < 0)
    {
        return false;
    }
    if (child == 0)
    {
        // A second fork, so the program is not this editor's child and leaves no zombie.
        if (fork() == 0)
        {
            const int nul = open("/dev/null", O_RDWR);
            if (nul >= 0)
            {
                dup2(nul, STDOUT_FILENO);
                dup2(nul, STDERR_FILENO);
            }
            std::vector<char*> argv;
            for (const std::string& argument : arguments)
            {
                argv.push_back(const_cast<char*>(argument.c_str()));
            }
            argv.push_back(nullptr);
            execvp(argv[0], argv.data());
            _exit(127);
        }
        _exit(0);
    }
    int status = 0;
    waitpid(child, &status, 0);
    return true;
}

enum class DialogKind
{
    Open,
    Save,
    Folder
};

// The desktop's own file dialog, through zenity (GNOME and most others) or kdialog (KDE).
// patterns is "*.png *.jpg"; empty shows every file. start is a folder to open on, or the file
// a save dialog proposes.
bool linuxFileDialog(
    DialogKind kind,
    const char* title,
    const char* filterName,
    const char* patterns,
    const std::filesystem::path& start,
    std::filesystem::path& outPath)
{
    std::error_code ec;
    std::string startText = start.empty() ? std::string() : start.string();
    if (!startText.empty() && std::filesystem::is_directory(start, ec) && startText.back() != '/')
    {
        startText += '/';
    }
    std::string answer;
#if defined(__APPLE__)
    // macOS: the system's own panel, asked for through osascript (AppleScript), which is part
    // of the system. It answers with the POSIX path, or fails when the panel is cancelled.
    {
        const auto quoted = [](const std::string& text) {
            std::string out = "\"";
            for (const char c : text)
            {
                if (c == '"' || c == '\\')
                {
                    out += '\\';
                }
                out += c;
            }
            out += '"';
            return out;
        };
        std::string script = "POSIX path of (choose ";
        script += kind == DialogKind::Folder ? "folder" : (kind == DialogKind::Save ? "file name" : "file");
        script += " with prompt " + quoted(title ? title : "");
        if (kind == DialogKind::Open && patterns && patterns[0] != '\0')
        {
            // "*.png *.json" becomes {"png", "public.json"}: an extension of four letters goes
            // by its type identifier, or the panel greys out the files that have it.
            const std::string types = macFileTypes(patterns);
            if (!types.empty())
            {
                script += " of type {" + types + "}";
            }
        }
        if (!startText.empty())
        {
            if (kind == DialogKind::Save && !std::filesystem::is_directory(start, ec))
            {
                script += " default name " + quoted(start.filename().string());
                if (start.has_parent_path())
                {
                    script += " default location (POSIX file " + quoted(start.parent_path().string()) + ")";
                }
            }
            else
            {
                script += " default location (POSIX file " + quoted(startText) + ")";
            }
        }
        script += ")";
        (void)filterName;
        // osascript shows the panel itself: it comes to the front first, or it opens behind.
        if (runForOutput({"osascript", "-e", "tell current application to activate", "-e", script}, answer) == 0
            && !answer.empty())
        {
            while (answer.size() > 1 && answer.back() == '/')
            {
                answer.pop_back();
            }
            outPath = std::filesystem::path(answer);
            return true;
        }
        return false;
    }
#else
    {
        std::vector<std::string> zenity = {"zenity", "--file-selection", std::string("--title=") + title};
        if (kind == DialogKind::Save)
        {
            zenity.push_back("--save");
            zenity.push_back("--confirm-overwrite");
        }
        if (kind == DialogKind::Folder)
        {
            zenity.push_back("--directory");
        }
        if (!startText.empty())
        {
            zenity.push_back("--filename=" + startText);
        }
        if (patterns && patterns[0] != '\0')
        {
            zenity.push_back(std::string("--file-filter=") + filterName + " | " + patterns);
            zenity.push_back("--file-filter=All files | *");
        }
        const int code = runForOutput(zenity, answer);
        if (code == 0 && !answer.empty())
        {
            outPath = std::filesystem::path(answer);
            return true;
        }
        if (code != 127)
        {
            return false;
        }
    }
    std::vector<std::string> kdialog = {"kdialog", "--title", title};
    if (kind == DialogKind::Folder)
    {
        kdialog.push_back("--getexistingdirectory");
        kdialog.push_back(startText.empty() ? "." : startText);
    }
    else
    {
        kdialog.push_back(kind == DialogKind::Save ? "--getsavefilename" : "--getopenfilename");
        kdialog.push_back(startText.empty() ? "." : startText);
        if (patterns && patterns[0] != '\0')
        {
            kdialog.push_back(std::string(filterName) + " (" + patterns + ")");
        }
    }
    if (runForOutput(kdialog, answer) == 0 && !answer.empty())
    {
        outPath = std::filesystem::path(answer);
        return true;
    }
    return false;
#endif
}

} // namespace
#endif

bool openModelFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter =
        L"Mesh (*.blend;*.fbx;*.obj;*.gltf;*.glb;*.dae;*.stl;*.ply;*.3ds;*.3mf;*.x;*.x3d;*.dxf)\0"
        L"*.blend;*.fbx;*.obj;*.gltf;*.glb;*.dae;*.stl;*.ply;*.3ds;*.3mf;*.x;*.x3d;*.dxf\0"
        L"More 3D (*.ase;*.ac;*.b3d;*.bvh;*.cob;*.csm;*.hmp;*.ifc;*.lwo;*.lws;*.m3d;*.md2;*.md3;*.md5mesh;*.mdl;*.ms3d;*.ndo;*.nff;*.off;*.ogex;*.pmx;*.pmd;*.smd;*.xgl;*.zgl;*.irr;*.irrmesh;*.amf;*.bsp)\0"
        L"*.ase;*.ac;*.b3d;*.bvh;*.cob;*.csm;*.hmp;*.ifc;*.lwo;*.lws;*.m3d;*.md2;*.md3;*.md5mesh;*.mdl;*.ms3d;*.ndo;*.nff;*.off;*.ogex;*.pmx;*.pmd;*.smd;*.xgl;*.zgl;*.irr;*.irrmesh;*.amf;*.bsp\0"
        L"All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Import mesh";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(
        DialogKind::Open,
        "Import mesh",
        "Mesh",
        "*.blend *.fbx *.obj *.gltf *.glb *.dae *.stl *.ply *.3ds *.3mf *.x *.x3d *.dxf",
        {},
        outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool openImageFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter =
        L"Images (*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.tif;*.tiff)\0*.png;*.jpg;*.jpeg;*.bmp;*.tga;*.tif;*.tiff\0"
        L"All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Select texture";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(
        DialogKind::Open, "Select texture", "Images", "*.png *.jpg *.jpeg *.bmp *.tga *.tif *.tiff", {}, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool openAnyFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Pictures (*.png;*.jpg;*.jpeg;*.gif;*.webp)\0*.png;*.jpg;*.jpeg;*.gif;*.webp\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Send a file with the message";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    // Every file can be chosen: no filter.
    return linuxFileDialog(DialogKind::Open, "Send a file with the message", "", "", {}, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool openFolderInFileManager(const std::filesystem::path& folder)
{
    std::error_code ec;
    if (folder.empty() || !std::filesystem::is_directory(folder, ec))
    {
        return false;
    }
#ifdef _WIN32
    const std::wstring wide = folder.wstring();
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(result) > 32;
#elif defined(__APPLE__)
    return startDetached({"open", folder.string()});
#elif defined(__linux__)
    return startDetached({"xdg-open", folder.string()});
#else
    return false;
#endif
}

bool openAudioFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Audio (*.wav;*.ogg)\0*.wav;*.ogg\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Import audio";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(DialogKind::Open, "Import audio", "Audio", "*.wav *.ogg", {}, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool openVideoFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter =
        L"Video (*.mpg;*.mpeg;*.mp4;*.mov;*.webm;*.avi;*.mkv;*.m4v;*.wmv)\0*.mpg;*.mpeg;*.mp4;*.mov;*.webm;*.avi;*.mkv;*.m4v;*.wmv\0"
        L"All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Import video";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(
        DialogKind::Open, "Import video", "Video", "*.mpg *.mpeg *.mp4 *.mov *.webm *.avi *.mkv *.m4v *.wmv", {}, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool openEffekseerFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Effekseer effect (*.efkefc;*.efkproj)\0*.efkefc;*.efkproj\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Import Effekseer effect";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(
        DialogKind::Open, "Import Effekseer effect", "Effekseer effect", "*.efkefc *.efkproj", {}, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool openUiJsonFileDialog(std::filesystem::path& outPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"UI Document (*.json)\0*.json\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Open UI Document";
    ofn.lpstrDefExt = L"json";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(DialogKind::Open, "Open UI Document", "UI Document", "*.json", {}, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool saveUiJsonFileDialog(std::filesystem::path& outPath, const std::filesystem::path& defaultPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    if (!defaultPath.empty())
    {
        wcsncpy_s(file, defaultPath.wstring().c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"UI Document (*.json)\0*.json\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Save UI Document";
    ofn.lpstrDefExt = L"json";
    if (!defaultPath.empty() && defaultPath.has_parent_path())
    {
        // Initial directory hint via lpstrInitialDir is optional; path in file buffer is enough.
    }
    if (!GetSaveFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    if (!linuxFileDialog(DialogKind::Save, "Save UI Document", "UI Document", "*.json", defaultPath, outPath))
    {
        return false;
    }
    // The default extension, as the Windows dialog adds it.
    if (!outPath.has_extension())
    {
        outPath += ".json";
    }
    return true;
#else
    (void)outPath;
    (void)defaultPath;
    return false;
#endif
}

bool openSceneJsonFileDialog(std::filesystem::path& outPath, const std::filesystem::path& startDir)
{
#ifdef _WIN32
    std::error_code startError;
    if (!startDir.empty() && std::filesystem::is_directory(startDir, startError))
    {
        // The older dialog below opens on the folder Windows remembers for the program;
        // only this one can be told where to open.
        const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        const bool uninit = SUCCEEDED(init);
        IFileOpenDialog* dialog = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))) && dialog)
        {
            const COMDLG_FILTERSPEC filters[] = {{L"Scene (*.json)", L"*.json"}, {L"All files (*.*)", L"*.*"}};
            dialog->SetFileTypes(2, filters);
            dialog->SetDefaultExtension(L"json");
            dialog->SetTitle(L"Open Scene");
            DWORD options = 0;
            dialog->GetOptions(&options);
            dialog->SetOptions(options | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_FILEMUSTEXIST | FOS_NOCHANGEDIR);
            IShellItem* folder = nullptr;
            std::filesystem::path absolute = std::filesystem::absolute(startDir, startError);
            absolute.make_preferred();
            if (SUCCEEDED(SHCreateItemFromParsingName(absolute.c_str(), nullptr, IID_PPV_ARGS(&folder))) && folder)
            {
                dialog->SetFolder(folder);
                folder->Release();
            }
            bool ok = false;
            if (SUCCEEDED(dialog->Show(nullptr)))
            {
                IShellItem* item = nullptr;
                if (SUCCEEDED(dialog->GetResult(&item)) && item)
                {
                    PWSTR display = nullptr;
                    if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &display)) && display)
                    {
                        outPath = display;
                        CoTaskMemFree(display);
                        ok = true;
                    }
                    item->Release();
                }
            }
            dialog->Release();
            if (uninit)
            {
                CoUninitialize();
            }
            return ok;
        }
        if (uninit)
        {
            CoUninitialize();
        }
    }
    wchar_t file[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Scene (*.json)\0*.json\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Open Scene";
    ofn.lpstrDefExt = L"json";
    if (!GetOpenFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    return linuxFileDialog(DialogKind::Open, "Open Scene", "Scene", "*.json", startDir, outPath);
#else
    (void)outPath;
    return false;
#endif
}

bool saveSceneJsonFileDialog(std::filesystem::path& outPath, const std::filesystem::path& defaultPath)
{
#ifdef _WIN32
    wchar_t file[MAX_PATH]{};
    if (!defaultPath.empty())
    {
        wcsncpy_s(file, defaultPath.wstring().c_str(), _TRUNCATE);
    }
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.lpstrFilter = L"Scene (*.json)\0*.json\0All files (*.*)\0*.*\0";
    ofn.lpstrFile = file;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER;
    ofn.lpstrTitle = L"Save Scene";
    ofn.lpstrDefExt = L"json";
    if (!GetSaveFileNameW(&ofn))
    {
        return false;
    }
    outPath = std::filesystem::path(file);
    return true;
#elif defined(__linux__) || defined(__APPLE__)
    if (!linuxFileDialog(DialogKind::Save, "Save Scene", "Scene", "*.json", defaultPath, outPath))
    {
        return false;
    }
    if (!outPath.has_extension())
    {
        outPath += ".json";
    }
    return true;
#else
    (void)outPath;
    (void)defaultPath;
    return false;
#endif
}

bool openPathInDefaultApp(const std::filesystem::path& path)
{
#ifdef _WIN32
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec))
    {
        return false;
    }
    const std::wstring wide = path.wstring();
    const HINSTANCE result = ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(result) > 32;
#elif defined(__linux__) || defined(__APPLE__)
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec))
    {
        return false;
    }
#if defined(__APPLE__)
    return startDetached({"open", path.string()});
#else
    return startDetached({"xdg-open", path.string()});
#endif
#else
    (void)path;
    return false;
#endif
}

bool revealPathInFileManager(const std::filesystem::path& path)
{
#ifdef _WIN32
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec))
    {
        return false;
    }
    const std::wstring param = L"/select,\"" + path.wstring() + L"\"";
    const HINSTANCE result =
        ShellExecuteW(nullptr, L"open", L"explorer.exe", param.c_str(), nullptr, SW_SHOWNORMAL);
    return reinterpret_cast<intptr_t>(result) > 32;
#elif defined(__linux__) || defined(__APPLE__)
    // No one way to select a file in every file manager: its folder is opened.
    std::error_code ec;
    if (path.empty() || !std::filesystem::is_regular_file(path, ec))
    {
        return false;
    }
#if defined(__APPLE__)
    // Finder does select a file.
    return startDetached({"open", "-R", path.string()});
#else
    return startDetached({"xdg-open", path.parent_path().string()});
#endif
#else
    (void)path;
    return false;
#endif
}

bool pickFolderDialog(std::filesystem::path& outPath, const wchar_t* title)
{
#ifdef _WIN32
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool uninit = SUCCEEDED(init);

    IFileOpenDialog* dialog = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog));
    if (FAILED(hr) || !dialog)
    {
        if (uninit)
        {
            CoUninitialize();
        }
        return false;
    }

    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
    if (title)
    {
        dialog->SetTitle(title);
    }

    bool ok = false;
    hr = dialog->Show(nullptr);
    if (SUCCEEDED(hr))
    {
        IShellItem* item = nullptr;
        if (SUCCEEDED(dialog->GetResult(&item)) && item)
        {
            PWSTR display = nullptr;
            if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &display)) && display)
            {
                outPath = display;
                CoTaskMemFree(display);
                ok = true;
            }
            item->Release();
        }
    }
    dialog->Release();
    if (uninit)
    {
        CoUninitialize();
    }
    return ok;
#elif defined(__linux__) || defined(__APPLE__)
    const std::string narrowTitle = title ? std::filesystem::path(title).string() : std::string("Select folder");
    return linuxFileDialog(DialogKind::Folder, narrowTitle.c_str(), "", "", {}, outPath);
#else
    (void)outPath;
    (void)title;
    return false;
#endif
}
