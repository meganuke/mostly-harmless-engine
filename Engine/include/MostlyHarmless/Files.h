#pragma once

#include "MostlyHarmless/Api.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <sstream>
#include <streambuf>
#include <string>
#include <utility>
#include <vector>

// Reading the game's files. A built game may carry its content in one pack file in place of
// a folder of loose files; what reads through here does not know which.
//
// A pack is mounted on a folder: the file `<folder>/ui/menu.json` is the pack's entry
// `ui/menu.json`. Paths are compared without case and with either slash. A loose file on disk
// with the same path wins over the pack's, so a file can be patched, or tried, without making
// the pack again.
//
// Code that opens a project file itself (std::ifstream, fopen) only sees loose files.
namespace mh::files
{

// A loose file, or an entry of a mounted pack.
MH_API bool exists(const std::filesystem::path& path);
// The whole file. False when it is neither on disk nor in a pack; nothing is logged.
MH_API bool read(const std::filesystem::path& path, std::vector<std::uint8_t>& out);
// A .json that a pack holds in binary (PackFolderOptions::binaryJson) comes as JSON text.
MH_API bool readText(const std::filesystem::path& path, std::string& out);
// The same as read, for a caller built against another C++ runtime than this library: the
// WebGPU backend's own DLL always uses the release runtime, so in a Debug build no standard
// container may cross the call (Stream, read and exists must not be used from there).
// `utf8Path` is UTF-8. `take` is called once, with the file's bytes, which are valid only
// during that call. False, and no call, when the file is neither on disk nor in a pack.
MH_API bool readRaw(const char* utf8Path, void (*take)(void* user, const void* data, std::size_t size), void* user);
// How many bytes it has. False when it is neither on disk nor in a pack.
MH_API bool size(const std::filesystem::path& path, std::uint64_t& out);
// The first `bytes` of the file, all of it when it is shorter: for a header. The rest is not
// read where the file lies whole on disk (a loose file, a pack entry that is not deflated).
// False when it is neither on disk nor in a pack.
MH_API bool readStart(const std::filesystem::path& path, std::size_t bytes, std::vector<std::uint8_t>& out);
// Where a file's bytes lie on disk, for what plays a long file a part at a time (a music
// stream, a video) and must not hold all of it: the loose file itself, or the pack and the
// place of the entry in it.
struct Section
{
    std::filesystem::path file;
    std::uint64_t offset = 0;
    std::uint64_t size = 0;
};
// False when the file is neither on disk nor in a pack, and for a pack entry that is deflated
// (sound and video never are): that one can only be read whole.
MH_API bool section(const std::filesystem::path& path, Section& out);

// Reads a section as if it were a file of its own. One reader, one thread.
class MH_API SectionReader
{
public:
    SectionReader() = default;
    ~SectionReader();
    SectionReader(const SectionReader&) = delete;
    SectionReader& operator=(const SectionReader&) = delete;

    bool open(const Section& section);
    void close();
    bool isOpen() const { return m_file != nullptr; }
    // How many bytes were read: fewer than asked at the end of the section.
    std::size_t read(void* out, std::size_t bytes);
    // From the start of the section. False past its end.
    bool seek(std::uint64_t position);
    std::uint64_t tell() const { return m_position; }
    std::uint64_t size() const { return m_size; }

private:
    void* m_file = nullptr;
    std::uint64_t m_offset = 0;
    std::uint64_t m_size = 0;
    std::uint64_t m_position = 0;
};

// The files directly in `folder` (not in its subfolders) whose name ends with `extension`
// (".json", compared without case; empty for all), loose and packed, each once, sorted.
MH_API std::vector<std::filesystem::path> list(const std::filesystem::path& folder, const std::string& extension);

// Opens `pack` and serves its entries under `folder`. False when the file is not a pack.
// Mounting the same pack on the same folder again does nothing.
MH_API bool mount(const std::filesystem::path& pack, const std::filesystem::path& folder);
MH_API void unmountAll();
MH_API int mountedPackCount();
// True when the path is served from a pack (there is no loose file).
MH_API bool packed(const std::filesystem::path& path);

// Takes the place of a std::ifstream that reads a text file of the project (a data .json the
// game's code parses): std::ifstream and std::filesystem::exists see loose files only, and an
// optimized package has the project's files inside its pack. The text is readText's, so a
// packed .json comes as JSON text. It fails (operator!) when the file is in neither place.
class TextStream : public std::istringstream
{
public:
    explicit TextStream(const std::filesystem::path& path)
    {
        std::string text;
        if (mh::files::readText(path, text))
        {
            str(text);
        }
        else
        {
            setstate(std::ios::failbit);
        }
    }
};

// Takes the place of a std::ifstream opened for reading: the whole file is read when it is
// made, and it is then read, sought and tested like that stream. It fails (operator!) when
// the file is neither on disk nor in a pack.
class Stream : public std::istream
{
public:
    explicit Stream(const std::filesystem::path& path) : std::istream(nullptr)
    {
        rdbuf(&m_buffer);
        if (mh::files::read(path, m_buffer.bytes))
        {
            m_buffer.reset();
        }
        else
        {
            setstate(std::ios::failbit);
        }
    }

private:
    struct Buffer : std::streambuf
    {
        std::vector<std::uint8_t> bytes;

        void reset()
        {
            char* begin = reinterpret_cast<char*>(bytes.data());
            setg(begin, begin, begin + bytes.size());
        }

    protected:
        pos_type seekoff(off_type offset, std::ios_base::seekdir way, std::ios_base::openmode) override
        {
            off_type base = 0;
            if (way == std::ios_base::cur)
            {
                base = gptr() - eback();
            }
            else if (way == std::ios_base::end)
            {
                base = egptr() - eback();
            }
            const off_type target = base + offset;
            if (target < 0 || target > egptr() - eback())
            {
                return pos_type(off_type(-1));
            }
            setg(eback(), eback() + target, egptr());
            return pos_type(target);
        }

        pos_type seekpos(pos_type position, std::ios_base::openmode which) override
        {
            return seekoff(off_type(position), std::ios_base::beg, which);
        }
    };

    Buffer m_buffer;
};

// A zlib stream of the bytes, as a pack entry is deflated: what a browser's
// DecompressionStream("deflate") reads back. Empty when the input is empty or too large.
MH_API std::vector<std::uint8_t> deflate(const void* data, std::size_t size);

// The name a built game's pack has, beside the executable or in the project folder.
inline constexpr const char* kContentPackName = "content.mhpack";
// In the shared pack when scenes have packs of their own: a JSON object, scene path (lowered,
// '/') to its pack's file name.
inline constexpr const char* kScenePacksManifest = "scenepacks.json";

// A scene is about to be loaded from this file. A player that fetches packs as it goes (the
// web page) sets a hook that brings the scene's pack first; elsewhere nothing happens.
MH_API void setScenePrepare(void (*hook)(const std::filesystem::path& scene));
MH_API void prepareScene(const std::filesystem::path& scene);
// In a game built with a pack per scene: the file name of the pack that holds this scene's own
// files, from scenepacks.json (read once). Empty when the scene has none, or the game has one pack.
MH_API std::string scenePackOf(const std::filesystem::path& scene);

// Writes a pack. Entries are added by the path they will have under the mount folder, then
// finish() writes the index. The file is not a pack until finish() returns true.
class MH_API PackWriter
{
public:
    PackWriter();
    ~PackWriter();
    PackWriter(const PackWriter&) = delete;
    PackWriter& operator=(const PackWriter&) = delete;

    // On by default: an entry is deflated when that saves a tenth of it or more.
    void setCompress(bool compress);
    bool open(const std::filesystem::path& pack);
    bool add(const std::string& entry, const void* data, std::size_t size);
    bool addFile(const std::string& entry, const std::filesystem::path& source);
    bool finish();
    int entryCount() const;

private:
    struct Impl;
    Impl* m_impl = nullptr;
};

struct PackFolderResult
{
    int packed = 0;
    // JSON documents written as binary.
    int binaryJson = 0;
    // Left as loose files, by their path under the folder.
    std::vector<std::string> loose;
    // With packPerScene: the packs written beside the shared one, each with the files only
    // its scene names.
    struct ScenePack
    {
        std::string scene;
        std::string pack;
        std::uint64_t bytes = 0;
        bool startup = false;
    };
    std::vector<ScenePack> scenePacks;
    // What the scenes of the project (project.json "scenes", or scene.json alone) name, before
    // deflating: files that two scenes or more name, and files no scene names. The second
    // kind may be loaded by code, or not be used at all: `unnamed` lists them with their
    // sizes, for whoever wants to clear a project of what it does not use.
    std::vector<std::pair<std::string, std::uint64_t>> unnamed;
    // With leaveOutUnnamed: what was left out, with sizes. `unnamed` is then what nothing
    // named and the keep list held on to.
    std::vector<std::pair<std::string, std::uint64_t>> leftOut;
    std::uint64_t leftOutBytes = 0;
    int sharedFiles = 0;
    std::uint64_t sharedBytes = 0;
    int unnamedFiles = 0;
    std::uint64_t unnamedBytes = 0;
    std::uint64_t packBytes = 0;
    std::string error;
};

struct PackFolderOptions
{
    // Each .json that parses is written as MessagePack.
    bool binaryJson = true;
    // Entries are deflated where it pays (meshes, clips, documents, shaders). Reading one
    // costs its inflation.
    bool compress = true;
    // The files that went in are deleted from the folder, and folders left empty with them.
    bool removePacked = false;
    // Paths under the folder that stay loose whatever the rules say (compared without case).
    std::vector<std::string> keepLoose;
    // True: only keepLoose stays loose; everything else goes in. The web page's pack is made
    // this way: the page unpacks it into the player's own file system, where any code finds
    // the files.
    bool packEverythingElse = false;
    // The files that only one scene of the project names (project.json "scenes") go into a
    // pack of that scene's, "scene-<name>.mhpack", beside the shared one. On the desktop every
    // pack is mounted at start; a web page fetches a scene's pack when the scene is first
    // loaded. What a scene's code loads without the scene's file naming it is not seen: it
    // stays in the shared pack unless another scene names it.
    bool packPerScene = false;
    // Files that nothing names are left out of the pack, and taken out of the folder with
    // removePacked: a file is named by a scene of the project's list (by its path or by the id
    // of a library asset, directly or through a document the scene names), by project.json
    // outside its library, by one of the engine's own files, or by a string in `alsoNamed`.
    // Nothing is left out of a project that has no scene to read.
    bool leaveOutUnnamed = false;
    // More names, each tried as a path and as a library id: the strings of the game's code.
    // One that is the start of a path with a folder in it ("audio/sfx/", "prefabs/fx_")
    // names every file whose path starts with it: the code builds the rest at run time.
    // A texture named as an image that is gone is named by its compressed copy.
    std::vector<std::string> alsoNamed;
    // Kept whatever names it: a path, or a folder or prefix ending in '/' or '*'.
    std::vector<std::string> keep;
};

// Turns a folder laid out as a game runs from it (a project, or a staged build) into a pack
// plus the few files that stay loose. Every file under `folder` goes into `pack` except:
// executables and libraries (.exe, .dll, .pdb), engine.json and build.json, licence texts,
// anything under docs/ (the game's own data, which its code may open itself), and other packs.
// The renderers' shaders go in: they are read through mh::files like the rest. False, with `result.error`,
// when the pack is not written.
MH_API bool packFolder(const std::filesystem::path& folder, const std::filesystem::path& pack,
                       const PackFolderOptions& options, PackFolderResult& result);

} // namespace mh::files
