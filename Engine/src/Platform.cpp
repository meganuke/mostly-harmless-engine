#include "Platform.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Layer.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <cerrno>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__linux__) || defined(__APPLE__)
#include <signal.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <vector>
#endif

namespace mh
{

std::filesystem::path executableDir()
{
#ifdef _WIN32
    wchar_t buffer[MAX_PATH];
    const DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
    if (length == 0 || length == MAX_PATH)
    {
        return std::filesystem::current_path();
    }
    return std::filesystem::path(buffer).parent_path();
#elif defined(__linux__)
    // The running program's own file. Shaders, engine.json and the libraries sit beside it,
    // wherever it was started from.
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec || self.empty())
    {
        return std::filesystem::current_path();
    }
    return self.parent_path();
#elif defined(__APPLE__)
    // The same on macOS: the program's own file, with any link in its path followed.
    std::uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::vector<char> buffer(size + 1u, '\0');
    if (_NSGetExecutablePath(buffer.data(), &size) != 0)
    {
        return std::filesystem::current_path();
    }
    std::error_code ec;
    const std::filesystem::path self = std::filesystem::canonical(buffer.data(), ec);
    if (ec || self.empty())
    {
        return std::filesystem::current_path();
    }
    return self.parent_path();
#else
    return std::filesystem::current_path();
#endif
}

namespace
{

// A built game may carry its content in one pack beside where its loose files would be. It is
// mounted on that folder the first time the folder is looked at, so every later read finds
// the pack's files there. Mounting again does nothing.
void mountContentPack(const std::filesystem::path& dir)
{
    std::error_code ec;
    const std::filesystem::path pack = dir / files::kContentPackName;
    if (std::filesystem::is_regular_file(pack, ec))
    {
        files::mount(pack, dir);
        // And the packs of its scenes, when the game was built with one per scene.
        std::filesystem::directory_iterator it(dir, ec);
        const std::filesystem::directory_iterator end;
        for (; !ec && it != end; it.increment(ec))
        {
            std::error_code entryEc;
            const std::string name = pathToUtf8(it->path().filename());
            if (it->is_regular_file(entryEc) && name.size() > 13 && name.compare(0, 6, "scene-") == 0 &&
                name.compare(name.size() - 7, 7, ".mhpack") == 0)
            {
                files::mount(it->path(), dir);
            }
        }
    }
}

bool directoryHasScene(const std::filesystem::path& dir)
{
    mountContentPack(dir);
    std::error_code ec;
    return mh::files::exists(dir / "scene.json");
}

std::filesystem::path discoverContentDir()
{
    std::error_code ec;
    const auto cwd = std::filesystem::current_path(ec);
    if (!ec)
    {
        if (directoryHasScene(cwd / "Content"))
        {
            return cwd / "Content";
        }
        if (directoryHasScene(cwd))
        {
            return cwd;
        }
    }

    std::filesystem::path dir = executableDir();
    for (int i = 0; i < 8 && !dir.empty(); ++i)
    {
        if (directoryHasScene(dir / "Content"))
        {
            return dir / "Content";
        }
        if (directoryHasScene(dir))
        {
            return dir;
        }
        const auto parent = dir.parent_path();
        if (parent == dir)
        {
            break;
        }
        dir = parent;
    }

    logError("Content/scene.json not found; looked next to the repo and the executable");
    return executableDir() / "Content";
}

std::filesystem::path g_contentOverride;
bool g_contentOverrideSet = false;

std::filesystem::path normalizedDir(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path canon = std::filesystem::weakly_canonical(path, ec);
    if (ec)
    {
        canon = path.lexically_normal();
    }
    return canon;
}

} // namespace

std::filesystem::path contentDir()
{
    if (g_contentOverrideSet)
    {
        return g_contentOverride;
    }
    static const std::filesystem::path discovered = discoverContentDir();
    return discovered;
}

void setContentDir(const std::filesystem::path& path)
{
    g_contentOverride = normalizedDir(path);
    g_contentOverrideSet = true;
    reloadCollisionLayersFromProject(g_contentOverride / "project.json");
}

bool contentDirOverridden()
{
    return g_contentOverrideSet;
}

void clearContentDirOverride()
{
    g_contentOverride.clear();
    g_contentOverrideSet = false;
}

std::string pathToUtf8(const std::filesystem::path& path)
{
#ifdef _WIN32
    const std::wstring wide = path.wstring();
    if (wide.empty())
    {
        return {};
    }
    const int size = WideCharToMultiByte(
        CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (size <= 0)
    {
        return {};
    }
    std::string out(static_cast<std::size_t>(size), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), out.data(), size, nullptr, nullptr);
    return out;
#else
    return path.string();
#endif
}

std::filesystem::path pathFromUtf8(const std::string& text)
{
#ifdef _WIN32
    if (text.empty())
    {
        return {};
    }
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (size <= 0)
    {
        return {};
    }
    std::wstring wide(static_cast<std::size_t>(size), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), wide.data(), size);
    return std::filesystem::path(wide);
#else
    return std::filesystem::path(text);
#endif
}

bool isProjectDirectory(const std::filesystem::path& path)
{
    mountContentPack(path);
    std::error_code ec;
    return std::filesystem::is_directory(path, ec) && mh::files::exists(path / "project.json");
}

bool tryUseProjectDirectory(const std::filesystem::path& path)
{
    std::filesystem::path root;
    if (isProjectDirectory(path))
    {
        root = path;
    }
    else if (isProjectDirectory(path / "Content"))
    {
        root = path / "Content";
    }
    else
    {
        return false;
    }
    if (!directoryHasScene(root))
    {
        return false;
    }
    setContentDir(root);
    return true;
}

namespace
{

unsigned long ownProcessId()
{
#ifdef _WIN32
    return static_cast<unsigned long>(GetCurrentProcessId());
#elif defined(__linux__) || defined(__APPLE__)
    return static_cast<unsigned long>(getpid());
#else
    return 0;
#endif
}

bool processRunning(unsigned long id)
{
#ifdef _WIN32
    const HANDLE process = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, static_cast<DWORD>(id));
    if (!process)
    {
        // One that may not be opened is there. One that does not exist is not.
        return GetLastError() == ERROR_ACCESS_DENIED;
    }
    const bool running = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return running;
#elif defined(__linux__) || defined(__APPLE__)
    return kill(static_cast<pid_t>(id), 0) == 0 || errno == EPERM;
#else
    (void)id;
    return false;
#endif
}

} // namespace

std::filesystem::path processFolder(const std::filesystem::path& parent)
{
    if (parent.empty())
    {
        return {};
    }
    const unsigned long own = ownProcessId();
    // The folders of the processes that are gone, listed before any is removed. One named
    // with the id of a process that is running is that process's, or will be removed once
    // whatever took the id is gone.
    std::vector<std::filesystem::path> gone;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(parent, std::filesystem::directory_options::skip_permission_denied, ec), end;
         !ec && it != end;
         it.increment(ec))
    {
        std::error_code entryError;
        if (!it->is_directory(entryError))
        {
            continue;
        }
        const std::string name = pathToUtf8(it->path().filename());
        if (name.empty() || name.size() > 10 || name.find_first_not_of("0123456789") != std::string::npos)
        {
            continue;
        }
        const unsigned long id = std::strtoul(name.c_str(), nullptr, 10);
        if (id != own && !processRunning(id))
        {
            gone.push_back(it->path());
        }
    }
    for (const std::filesystem::path& folder : gone)
    {
        std::error_code removeError;
        std::filesystem::remove_all(folder, removeError);
    }
    const std::filesystem::path folder = parent / std::to_string(own);
    ec.clear();
    std::filesystem::create_directories(folder, ec);
    return ec ? std::filesystem::path() : folder;
}

std::filesystem::path builtinPauseDocument()
{
    std::error_code ec;
    const auto fromContent = contentDir() / "ui" / "pause.json";
    if (mh::files::exists(fromContent))
    {
        return fromContent;
    }

    const auto besideExe = executableDir() / "ui" / "pause.json";
    if (mh::files::exists(besideExe))
    {
        return besideExe;
    }

    std::filesystem::path dir = executableDir();
    for (int i = 0; i < 8 && !dir.empty(); ++i)
    {
        const auto candidate = dir / "Content" / "ui" / "pause.json";
        if (mh::files::exists(candidate))
        {
            return candidate;
        }
        const auto parent = dir.parent_path();
        if (parent == dir)
        {
            break;
        }
        dir = parent;
    }
    return {};
}

std::filesystem::path resolveResourcePath(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path relative = path;
    if (!relative.empty() && *relative.begin() == "resources")
    {
        std::filesystem::path rest;
        auto it = relative.begin();
        ++it;
        for (; it != relative.end(); ++it)
        {
            rest /= *it;
        }
        if (!rest.empty())
        {
            relative = rest;
        }
    }

    if (relative.is_absolute() && (std::filesystem::exists(relative, ec) || mh::files::exists(relative)))
    {
        return relative;
    }
    // A chosen project must win over a scene.json sitting in the process working directory.
    if (!g_contentOverrideSet && (std::filesystem::exists(relative, ec) || mh::files::exists(relative)))
    {
        return std::filesystem::absolute(relative);
    }

    const auto fromContent = contentDir() / relative;
    if ((std::filesystem::exists(fromContent, ec) || mh::files::exists(fromContent)))
    {
        return fromContent;
    }

    const auto fromExe = executableDir() / relative;
    if ((std::filesystem::exists(fromExe, ec) || mh::files::exists(fromExe)))
    {
        return fromExe;
    }

    return fromContent;
}

bool readTextFile(const std::filesystem::path& path, std::string& out)
{
    mh::files::Stream file(path);
    if (!file)
    {
        logError("Failed to open file: %s", path.string().c_str());
        return false;
    }

    std::ostringstream ss;
    ss << file.rdbuf();
    out = ss.str();
    return true;
}

bool readBinaryFile(const std::filesystem::path& path, std::vector<std::uint32_t>& out)
{
    mh::files::Stream file(path);
    if (!file)
    {
        logError("Failed to open file: %s", path.string().c_str());
        return false;
    }
    file.seekg(0, std::ios::end);

    const auto size = static_cast<std::size_t>(file.tellg());
    if (size == 0 || (size % sizeof(std::uint32_t)) != 0)
    {
        logError("File is not valid SPIR-V: %s", path.string().c_str());
        return false;
    }

    file.seekg(0, std::ios::beg);
    out.resize(size / sizeof(std::uint32_t));
    file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    return static_cast<bool>(file);
}

} // namespace mh
