#include "NativeDialog.h"

#include <cstdint>
#include <fstream>
#include <system_error>

#ifdef _WIN32
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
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

#ifdef _WIN32
namespace
{
// A picture as Windows keeps one in the clipboard (a header, then rows of blue, green and
// red, the last row first unless the height is below zero), written as a PNG.
bool writeClipboardBitmap(const BITMAPINFOHEADER* header, std::size_t bytes, const std::filesystem::path& file)
{
    if (bytes < sizeof(BITMAPINFOHEADER) || header->biSize < sizeof(BITMAPINFOHEADER) || header->biSize > bytes ||
        header->biPlanes != 1 || header->biWidth <= 0 || header->biHeight == 0 || header->biWidth > 16384 ||
        header->biHeight > 16384 || header->biHeight < -16384)
    {
        return false;
    }
    const bool fields = header->biCompression == BI_BITFIELDS;
    if ((header->biBitCount != 24 && header->biBitCount != 32) || (header->biCompression != BI_RGB && !(fields && header->biBitCount == 32)))
    {
        return false;
    }
    const int width = header->biWidth;
    const int height = header->biHeight < 0 ? -header->biHeight : header->biHeight;
    const bool topFirst = header->biHeight < 0;
    const std::size_t step = header->biBitCount / 8u;
    const std::size_t stride = ((static_cast<std::size_t>(width) * header->biBitCount + 31u) / 32u) * 4u;
    // After the header: the three masks of a header of the first kind that names them, and
    // the colours of a table, which a picture of this depth seldom has.
    const std::size_t offset = header->biSize + (fields && header->biSize == sizeof(BITMAPINFOHEADER) ? 12u : 0u) +
                               static_cast<std::size_t>(header->biClrUsed) * 4u;
    if (offset > bytes || stride * static_cast<std::size_t>(height) > bytes - offset)
    {
        return false;
    }
    const std::uint8_t* rows = reinterpret_cast<const std::uint8_t*>(header) + offset;
    mh::Image image;
    image.width = width;
    image.height = height;
    image.format = mh::PixelFormat::RGBA8Srgb;
    image.pixels.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
    bool anyAlpha = false;
    for (int y = 0; y < height; ++y)
    {
        const std::uint8_t* row = rows + stride * static_cast<std::size_t>(topFirst ? y : height - 1 - y);
        std::uint8_t* out = &image.pixels[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u];
        for (int x = 0; x < width; ++x)
        {
            const std::uint8_t* pixel = row + static_cast<std::size_t>(x) * step;
            out[0] = pixel[2];
            out[1] = pixel[1];
            out[2] = pixel[0];
            out[3] = step == 4 ? pixel[3] : 255;
            anyAlpha = anyAlpha || out[3] != 0;
            out += 4;
        }
    }
    // A picture taken of the screen leaves the fourth byte at nothing: it is not see-through.
    if (!anyAlpha)
    {
        for (std::size_t at = 3; at < image.pixels.size(); at += 4)
        {
            image.pixels[at] = 255;
        }
    }
    return mh::saveImage(file, image);
}
} // namespace
#endif

bool clipboardPictureToFile(const std::filesystem::path& file)
{
    std::error_code ec;
    std::filesystem::create_directories(file.parent_path(), ec);
#ifdef _WIN32
    if (!OpenClipboard(nullptr))
    {
        return false;
    }
    bool written = false;
    // As a PNG, when the program that put it there gave one: as it is.
    const UINT png = RegisterClipboardFormatW(L"PNG");
    if (png != 0 && IsClipboardFormatAvailable(png))
    {
        if (const HANDLE handle = GetClipboardData(png))
        {
            const SIZE_T size = GlobalSize(handle);
            if (const void* bytes = GlobalLock(handle))
            {
                if (size > 8)
                {
                    std::ofstream out(file, std::ios::binary | std::ios::trunc);
                    out.write(static_cast<const char*>(bytes), static_cast<std::streamsize>(size));
                    out.close();
                    written = !out.fail();
                }
                GlobalUnlock(handle);
            }
        }
    }
    if (!written && IsClipboardFormatAvailable(CF_DIB))
    {
        if (const HANDLE handle = GetClipboardData(CF_DIB))
        {
            const SIZE_T size = GlobalSize(handle);
            if (const void* bytes = GlobalLock(handle))
            {
                written = writeClipboardBitmap(static_cast<const BITMAPINFOHEADER*>(bytes), size, file);
                GlobalUnlock(handle);
            }
        }
    }
    CloseClipboard();
    return written;
#elif defined(__APPLE__)
    // The system's own way to read the clipboard as a PNG, through osascript.
    std::string place = "\"";
    for (const char c : file.string())
    {
        if (c == '"' || c == '\\')
        {
            place += '\\';
        }
        place += c;
    }
    place += '"';
    std::string answer;
    const int code = runForOutput(
        {"osascript", "-e", "set png to (the clipboard as \xC2\xAB" "class PNGf\xC2\xBB)", "-e",
         "set f to open for access POSIX file " + place + " with write permission", "-e", "set eof f to 0", "-e", "write png to f", "-e",
         "close access f"},
        answer);
    return code == 0 && std::filesystem::file_size(file, ec) > 8 && !ec;
#elif defined(__linux__)
    // Wayland's clipboard, or X's: whichever of the two tools is there and has a picture.
    std::string answer;
    runForOutput(
        {"sh", "-c",
         "wl-paste --type image/png > \"$0\" 2>/dev/null || xclip -selection clipboard -t image/png -o > \"$0\" 2>/dev/null",
         file.string()},
        answer);
    const std::uintmax_t size = std::filesystem::file_size(file, ec);
    if (ec || size <= 8)
    {
        std::filesystem::remove(file, ec);
        return false;
    }
    return true;
#else
    (void)file;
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
