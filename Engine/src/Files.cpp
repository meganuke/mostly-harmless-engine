#include "MostlyHarmless/Files.h"

#include "FilesJson.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <stb_image.h>
#include <stb_image_write.h>

// stb_image_write declares its deflate only beside its implementation (StbImageImporter.cpp).
extern "C" unsigned char* stbi_zlib_compress(unsigned char* data, int data_len, int* out_len, int quality);

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>

namespace mh::files
{

namespace
{

// The pack file: this header, the entries' bytes one after another, then the index the
// header points at. Numbers are little-endian.
//   header: "MHPK", u32 version, u32 entry count, u64 index offset
//   index, per entry: u16 path length, the path (UTF-8, '/'), u64 offset, u64 stored size,
//   u64 size. An entry whose stored size is smaller than its size is a zlib stream (deflate).
constexpr char kMagic[4] = {'M', 'H', 'P', 'K'};
constexpr std::uint32_t kVersion = 2;
constexpr std::size_t kHeaderSize = 4 + 4 + 4 + 8;

struct Entry
{
    std::uint64_t offset = 0;
    // Bytes in the pack; fewer than size when the entry is deflated.
    std::uint64_t stored = 0;
    std::uint64_t size = 0;
    // As written in the pack, for list().
    std::string path;
};

struct Pack
{
    std::filesystem::path file;
    // The mount folder, as a key: absolute, lowered, '/', ending in '/'.
    std::string folder;
    std::ifstream stream;
    std::mutex streamMutex;
    std::unordered_map<std::string, Entry> entries;
};

std::mutex g_mutex;
std::vector<std::unique_ptr<Pack>> g_packs;

// How a path is compared: absolute, without "." and "..", lowered, with '/'.
std::string keyOf(const std::filesystem::path& path)
{
    std::error_code ec;
    std::filesystem::path full = path.is_absolute() ? path : std::filesystem::absolute(path, ec);
    if (ec)
    {
        full = path;
    }
    std::string key = pathToUtf8(full.lexically_normal());
    for (char& c : key)
    {
        if (c == '\\')
        {
            c = '/';
        }
        else if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return key;
}

std::string entryKey(const std::string& entry)
{
    std::string key = entry;
    for (char& c : key)
    {
        if (c == '\\')
        {
            c = '/';
        }
        else if (c >= 'A' && c <= 'Z')
        {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    while (!key.empty() && key.front() == '/')
    {
        key.erase(key.begin());
    }
    return key;
}

bool looseFile(const std::filesystem::path& path)
{
    std::error_code ec;
    return std::filesystem::is_regular_file(path, ec);
}

// The pack that has the path and its entry. g_mutex held.
Pack* findPacked(const std::filesystem::path& path, const Entry*& entry)
{
    entry = nullptr;
    if (g_packs.empty())
    {
        return nullptr;
    }
    const std::string key = keyOf(path);
    // Later mounts first: a pack mounted over another wins.
    for (auto it = g_packs.rbegin(); it != g_packs.rend(); ++it)
    {
        Pack& pack = **it;
        if (key.size() <= pack.folder.size() || key.compare(0, pack.folder.size(), pack.folder) != 0)
        {
            continue;
        }
        const auto found = pack.entries.find(key.substr(pack.folder.size()));
        if (found != pack.entries.end())
        {
            entry = &found->second;
            return &pack;
        }
    }
    return nullptr;
}

template <typename T> bool readNumber(std::ifstream& in, T& out)
{
    unsigned char bytes[sizeof(T)];
    in.read(reinterpret_cast<char*>(bytes), sizeof(T));
    if (!in)
    {
        return false;
    }
    std::uint64_t value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i)
    {
        value |= static_cast<std::uint64_t>(bytes[i]) << (8 * i);
    }
    out = static_cast<T>(value);
    return true;
}

template <typename T> void writeNumber(std::ofstream& out, T value)
{
    unsigned char bytes[sizeof(T)];
    for (std::size_t i = 0; i < sizeof(T); ++i)
    {
        bytes[i] = static_cast<unsigned char>((static_cast<std::uint64_t>(value) >> (8 * i)) & 0xff);
    }
    out.write(reinterpret_cast<const char*>(bytes), sizeof(T));
}

bool readLoose(const std::filesystem::path& path, std::vector<std::uint8_t>& out)
{
    std::ifstream file(path, std::ios::in | std::ios::binary | std::ios::ate);
    if (!file)
    {
        return false;
    }
    const std::streamoff size = file.tellg();
    if (size < 0)
    {
        return false;
    }
    out.resize(static_cast<std::size_t>(size));
    file.seekg(0, std::ios::beg);
    if (size > 0)
    {
        file.read(reinterpret_cast<char*>(out.data()), static_cast<std::streamsize>(size));
    }
    return static_cast<bool>(file);
}

} // namespace

bool exists(const std::filesystem::path& path)
{
    if (looseFile(path))
    {
        return true;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const Entry* entry = nullptr;
    return findPacked(path, entry) != nullptr;
}

bool packed(const std::filesystem::path& path)
{
    if (looseFile(path))
    {
        return false;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const Entry* entry = nullptr;
    return findPacked(path, entry) != nullptr;
}

bool read(const std::filesystem::path& path, std::vector<std::uint8_t>& out)
{
    out.clear();
    if (looseFile(path))
    {
        return readLoose(path, out);
    }
    Pack* pack = nullptr;
    Entry entry;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const Entry* found = nullptr;
        pack = findPacked(path, found);
        if (!pack)
        {
            return false;
        }
        entry = *found;
    }
    // Packs are only taken away by unmountAll, which a game calls with nothing loading.
    std::vector<std::uint8_t> stored(static_cast<std::size_t>(entry.stored));
    {
        std::lock_guard<std::mutex> lock(pack->streamMutex);
        pack->stream.clear();
        pack->stream.seekg(static_cast<std::streamoff>(entry.offset), std::ios::beg);
        if (entry.stored > 0)
        {
            pack->stream.read(reinterpret_cast<char*>(stored.data()), static_cast<std::streamsize>(entry.stored));
        }
        if (!pack->stream)
        {
            logError("Pack %s: could not read '%s'", pathToUtf8(pack->file).c_str(), entry.path.c_str());
            return false;
        }
    }
    if (entry.stored == entry.size)
    {
        out = std::move(stored);
        return true;
    }
    // Inflated outside the lock: several files may be loading.
    out.resize(static_cast<std::size_t>(entry.size));
    const int written = stbi_zlib_decode_buffer(reinterpret_cast<char*>(out.data()), static_cast<int>(out.size()),
                                                reinterpret_cast<const char*>(stored.data()),
                                                static_cast<int>(stored.size()));
    if (written != static_cast<int>(out.size()))
    {
        out.clear();
        logError("Pack %s: '%s' is damaged", pathToUtf8(pack->file).c_str(), entry.path.c_str());
        return false;
    }
    return true;
}

bool size(const std::filesystem::path& path, std::uint64_t& out)
{
    out = 0;
    if (looseFile(path))
    {
        std::error_code ec;
        const std::uintmax_t bytes = std::filesystem::file_size(path, ec);
        if (ec)
        {
            return false;
        }
        out = static_cast<std::uint64_t>(bytes);
        return true;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const Entry* entry = nullptr;
    if (!findPacked(path, entry))
    {
        return false;
    }
    out = entry->size;
    return true;
}

bool readStart(const std::filesystem::path& path, std::size_t bytes, std::vector<std::uint8_t>& out)
{
    out.clear();
    Section where;
    if (section(path, where))
    {
        SectionReader reader;
        if (reader.open(where))
        {
            out.resize(static_cast<std::size_t>(std::min<std::uint64_t>(bytes, where.size)));
            out.resize(reader.read(out.data(), out.size()));
            return true;
        }
    }
    // Deflated in a pack: that one can only be read whole.
    if (!read(path, out))
    {
        return false;
    }
    if (out.size() > bytes)
    {
        out.resize(bytes);
    }
    return true;
}

bool section(const std::filesystem::path& path, Section& out)
{
    out = Section();
    if (looseFile(path))
    {
        std::error_code ec;
        const std::uintmax_t bytes = std::filesystem::file_size(path, ec);
        if (ec)
        {
            return false;
        }
        out.file = path;
        out.size = static_cast<std::uint64_t>(bytes);
        return true;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    const Entry* entry = nullptr;
    const Pack* pack = findPacked(path, entry);
    if (!pack || entry->stored != entry->size)
    {
        return false;
    }
    out.file = pack->file;
    out.offset = entry->offset;
    out.size = entry->size;
    return true;
}

namespace
{
bool seekFile(std::FILE* file, std::uint64_t position)
{
#if defined(_WIN32)
    return _fseeki64(file, static_cast<long long>(position), SEEK_SET) == 0;
#else
    return fseeko(file, static_cast<off_t>(position), SEEK_SET) == 0;
#endif
}
} // namespace

SectionReader::~SectionReader()
{
    close();
}

bool SectionReader::open(const Section& section)
{
    close();
#if defined(_WIN32)
    std::FILE* file = _wfopen(section.file.wstring().c_str(), L"rb");
#else
    std::FILE* file = std::fopen(section.file.string().c_str(), "rb");
#endif
    if (!file)
    {
        return false;
    }
    if (!seekFile(file, section.offset))
    {
        std::fclose(file);
        return false;
    }
    m_file = file;
    m_offset = section.offset;
    m_size = section.size;
    m_position = 0;
    return true;
}

void SectionReader::close()
{
    if (m_file)
    {
        std::fclose(static_cast<std::FILE*>(m_file));
        m_file = nullptr;
    }
    m_offset = 0;
    m_size = 0;
    m_position = 0;
}

std::size_t SectionReader::read(void* out, std::size_t bytes)
{
    if (!m_file || m_position >= m_size)
    {
        return 0;
    }
    const std::uint64_t left = m_size - m_position;
    if (bytes > left)
    {
        bytes = static_cast<std::size_t>(left);
    }
    const std::size_t got = std::fread(out, 1, bytes, static_cast<std::FILE*>(m_file));
    m_position += got;
    return got;
}

bool SectionReader::seek(std::uint64_t position)
{
    if (!m_file || position > m_size || !seekFile(static_cast<std::FILE*>(m_file), m_offset + position))
    {
        return false;
    }
    m_position = position;
    return true;
}

bool readRaw(const char* utf8Path, void (*take)(void* user, const void* data, std::size_t size), void* user)
{
    if (!utf8Path || !take)
    {
        return false;
    }
    std::vector<std::uint8_t> bytes;
    if (!read(pathFromUtf8(utf8Path), bytes))
    {
        return false;
    }
    take(user, bytes.data(), bytes.size());
    return true;
}

bool readText(const std::filesystem::path& path, std::string& out)
{
    std::vector<std::uint8_t> bytes;
    if (!read(path, bytes))
    {
        out.clear();
        return false;
    }
    // A .json inside an optimized package is MessagePack: text is asked for, text is given.
    if (looksLikeBinaryJson(bytes) && entryKey(pathToUtf8(path.extension())) == ".json")
    {
        try
        {
            out = nlohmann::json::from_msgpack(bytes.begin(), bytes.end()).dump();
            return true;
        }
        catch (const std::exception&)
        {
            // Not a document after all: the bytes as they are.
        }
    }
    out.assign(reinterpret_cast<const char*>(bytes.data()), bytes.size());
    return true;
}

std::vector<std::filesystem::path> list(const std::filesystem::path& folder, const std::string& extension)
{
    const std::string wanted = entryKey(extension);
    const auto matches = [&](const std::string& name) {
        if (wanted.empty())
        {
            return true;
        }
        const std::string lowered = entryKey(name);
        return lowered.size() >= wanted.size() &&
               lowered.compare(lowered.size() - wanted.size(), wanted.size(), wanted) == 0;
    };
    std::set<std::string> seen;
    std::vector<std::filesystem::path> out;
    std::error_code ec;
    std::filesystem::directory_iterator it(folder, ec);
    const std::filesystem::directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (!it->is_regular_file(entryEc))
        {
            continue;
        }
        const std::string name = pathToUtf8(it->path().filename());
        if (matches(name) && seen.insert(entryKey(name)).second)
        {
            out.push_back(folder / it->path().filename());
        }
    }
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        std::string key = keyOf(folder);
        if (key.empty() || key.back() != '/')
        {
            key.push_back('/');
        }
        for (const auto& pack : g_packs)
        {
            // The folder is the mount folder or inside it.
            if (key.size() < pack->folder.size() || key.compare(0, pack->folder.size(), pack->folder) != 0)
            {
                continue;
            }
            const std::string inside = key.substr(pack->folder.size());
            for (const auto& entry : pack->entries)
            {
                const std::string& path = entry.first;
                if (path.size() <= inside.size() || path.compare(0, inside.size(), inside) != 0)
                {
                    continue;
                }
                const std::string rest = path.substr(inside.size());
                if (rest.find('/') != std::string::npos || !matches(rest))
                {
                    continue;
                }
                if (seen.insert(rest).second)
                {
                    // The name as the pack wrote it, with its case.
                    const std::string& written = entry.second.path;
                    const std::size_t slash = written.find_last_of('/');
                    out.push_back(folder / pathFromUtf8(slash == std::string::npos ? written : written.substr(slash + 1)));
                }
            }
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::uint8_t> deflate(const void* data, std::size_t size)
{
    std::vector<std::uint8_t> out;
    if (!data || size == 0 || size > 0x7fffffffull)
    {
        return out;
    }
    int length = 0;
    unsigned char* made =
        stbi_zlib_compress(static_cast<unsigned char*>(const_cast<void*>(data)), static_cast<int>(size), &length, 8);
    if (made)
    {
        out.assign(made, made + length);
        std::free(made);
    }
    return out;
}

bool mount(const std::filesystem::path& packFile, const std::filesystem::path& folder)
{
    std::string folderKey = keyOf(folder);
    if (folderKey.empty() || folderKey.back() != '/')
    {
        folderKey.push_back('/');
    }
    const std::string fileKey = keyOf(packFile);
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        for (const auto& pack : g_packs)
        {
            if (pack->folder == folderKey && keyOf(pack->file) == fileKey)
            {
                return true;
            }
        }
    }
    auto pack = std::make_unique<Pack>();
    pack->file = packFile;
    pack->folder = folderKey;
    pack->stream.open(packFile, std::ios::in | std::ios::binary);
    if (!pack->stream)
    {
        return false;
    }
    char magic[4] = {};
    std::uint32_t version = 0;
    std::uint32_t count = 0;
    std::uint64_t indexOffset = 0;
    pack->stream.read(magic, 4);
    if (!pack->stream || std::memcmp(magic, kMagic, 4) != 0 || !readNumber(pack->stream, version) ||
        !readNumber(pack->stream, count) || !readNumber(pack->stream, indexOffset))
    {
        logError("Pack %s: not a pack file", pathToUtf8(packFile).c_str());
        return false;
    }
    if (version != kVersion)
    {
        logError("Pack %s: version %u, this player reads %u", pathToUtf8(packFile).c_str(), version, kVersion);
        return false;
    }
    pack->stream.seekg(static_cast<std::streamoff>(indexOffset), std::ios::beg);
    for (std::uint32_t i = 0; i < count; ++i)
    {
        std::uint16_t length = 0;
        if (!readNumber(pack->stream, length))
        {
            logError("Pack %s: the index is cut short", pathToUtf8(packFile).c_str());
            return false;
        }
        Entry entry;
        entry.path.resize(length);
        pack->stream.read(entry.path.data(), length);
        if (!pack->stream || !readNumber(pack->stream, entry.offset) || !readNumber(pack->stream, entry.stored) ||
            !readNumber(pack->stream, entry.size) || entry.offset + entry.stored > indexOffset ||
            entry.stored > entry.size || entry.size > 0x7fffffffull)
        {
            logError("Pack %s: the index is damaged", pathToUtf8(packFile).c_str());
            return false;
        }
        pack->entries[entryKey(entry.path)] = std::move(entry);
    }
    logInfo("Pack %s: %u files", pathToUtf8(packFile).c_str(), count);
    std::lock_guard<std::mutex> lock(g_mutex);
    g_packs.push_back(std::move(pack));
    return true;
}

void unmountAll()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    g_packs.clear();
}

int mountedPackCount()
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return static_cast<int>(g_packs.size());
}

struct PackWriter::Impl
{
    std::ofstream out;
    std::vector<Entry> entries;
    std::set<std::string> keys;
    bool failed = false;
    bool compress = true;
};

PackWriter::PackWriter() : m_impl(new Impl) {}

PackWriter::~PackWriter()
{
    delete m_impl;
}

bool PackWriter::open(const std::filesystem::path& pack)
{
    m_impl->entries.clear();
    m_impl->keys.clear();
    m_impl->failed = false;
    m_impl->out.open(pack, std::ios::out | std::ios::binary | std::ios::trunc);
    if (!m_impl->out)
    {
        m_impl->failed = true;
        return false;
    }
    // The header is written again by finish(), with the count and the index's place.
    const char zero[kHeaderSize] = {};
    m_impl->out.write(zero, kHeaderSize);
    return static_cast<bool>(m_impl->out);
}

bool PackWriter::add(const std::string& entry, const void* data, std::size_t size)
{
    if (m_impl->failed || !m_impl->out.is_open())
    {
        return false;
    }
    std::string path = entry;
    std::replace(path.begin(), path.end(), '\\', '/');
    while (!path.empty() && path.front() == '/')
    {
        path.erase(path.begin());
    }
    if (path.empty() || path.size() > 0xffff || !m_impl->keys.insert(entryKey(path)).second)
    {
        // Two entries that differ only in case would be one file to the reader.
        m_impl->failed = true;
        return false;
    }
    if (size > 0x7fffffffull)
    {
        m_impl->failed = true;
        return false;
    }
    Entry made;
    made.path = path;
    made.offset = static_cast<std::uint64_t>(m_impl->out.tellp());
    made.size = size;
    made.stored = size;
    // Deflated when that saves a tenth or more. Images, sound and video are compressed
    // already: not tried. A .wav is not, and is left as it is all the same: what is stored
    // whole can be played from the pack a part at a time (files::section), which a music
    // stream needs more than the pack needs the tenth. A virtualized mesh (.mhvmesh) is
    // read a page at a time the same way, and is left as it is for that.
    unsigned char* deflated = nullptr;
    int deflatedSize = 0;
    if (m_impl->compress && size >= 256)
    {
        const std::string key = entryKey(path);
        bool already = false;
        for (const char* tail : {".png", ".jpg", ".jpeg", ".ogg", ".mp3", ".flac", ".mpg", ".mpeg", ".wav", ".mhvmesh"})
        {
            const std::string end(tail);
            already = already || (key.size() >= end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0);
        }
        if (!already)
        {
            deflated = stbi_zlib_compress(static_cast<unsigned char*>(const_cast<void*>(data)), static_cast<int>(size),
                                          &deflatedSize, 8);
            if (deflated && static_cast<std::uint64_t>(deflatedSize) * 10 > static_cast<std::uint64_t>(size) * 9)
            {
                std::free(deflated);
                deflated = nullptr;
            }
        }
    }
    if (deflated)
    {
        made.stored = static_cast<std::uint64_t>(deflatedSize);
        m_impl->out.write(reinterpret_cast<const char*>(deflated), deflatedSize);
        std::free(deflated);
    }
    else if (size > 0)
    {
        m_impl->out.write(static_cast<const char*>(data), static_cast<std::streamsize>(size));
    }
    if (!m_impl->out)
    {
        m_impl->failed = true;
        return false;
    }
    m_impl->entries.push_back(std::move(made));
    return true;
}

bool PackWriter::addFile(const std::string& entry, const std::filesystem::path& source)
{
    std::vector<std::uint8_t> bytes;
    if (!readLoose(source, bytes))
    {
        m_impl->failed = true;
        return false;
    }
    return add(entry, bytes.data(), bytes.size());
}

bool PackWriter::finish()
{
    if (m_impl->failed || !m_impl->out.is_open())
    {
        return false;
    }
    const std::uint64_t indexOffset = static_cast<std::uint64_t>(m_impl->out.tellp());
    for (const Entry& entry : m_impl->entries)
    {
        writeNumber(m_impl->out, static_cast<std::uint16_t>(entry.path.size()));
        m_impl->out.write(entry.path.data(), static_cast<std::streamsize>(entry.path.size()));
        writeNumber(m_impl->out, entry.offset);
        writeNumber(m_impl->out, entry.stored);
        writeNumber(m_impl->out, entry.size);
    }
    m_impl->out.seekp(0, std::ios::beg);
    m_impl->out.write(kMagic, 4);
    writeNumber(m_impl->out, kVersion);
    writeNumber(m_impl->out, static_cast<std::uint32_t>(m_impl->entries.size()));
    writeNumber(m_impl->out, indexOffset);
    m_impl->out.flush();
    const bool ok = static_cast<bool>(m_impl->out);
    m_impl->out.close();
    return ok;
}

void PackWriter::setCompress(bool compress)
{
    m_impl->compress = compress;
}

int PackWriter::entryCount() const
{
    return static_cast<int>(m_impl->entries.size());
}

namespace
{

// Every string anywhere in a JSON document.
void collectStrings(const nlohmann::json& json, std::vector<std::string>& out)
{
    if (json.is_string())
    {
        out.push_back(json.get<std::string>());
    }
    else if (json.is_array() || json.is_object())
    {
        for (const auto& item : json)
        {
            collectStrings(item, out);
        }
    }
}

struct PackCandidate
{
    std::filesystem::path file;
    // As it will be in the pack, and that lowered.
    std::string relative;
    std::string key;
};

// Files the engine opens by a name of its own, whatever the scenes say.
bool engineReads(const std::string& key)
{
    return key.compare(0, 8, "shaders/") == 0 || key.compare(0, 7, "locale/") == 0 || key == "input.json" ||
           key == "startup.txt" || key == "ui/pause.json" || key == "ui/fonts/dejavusans.ttf" ||
           // The tooltip's fallback font (UiDocument.cpp); its page is named inside it.
           key == "ui/fonts/default.fnt";
}

// What names what. A scene names its files as strings in its JSON: a path under the folder, or
// the id of an asset of the project's library (project.json "assets"), whose own strings name
// files, or the id of one piece of a model the library holds in pieces, which names that
// piece's mesh. A document reached that way (a prefab, a UI document, a puppet, a font) is
// read for more, and a texture brings its compressed copies. A name inside a document may
// also be beside that document or under ui/, and a font may be named without its extension.
//
// `users[i]` is how many scenes name file i, plus 2 when something that belongs to no scene
// names it: the engine's own files, project.json outside its library, and `alsoNamed` (the
// strings of the behaviours' code). `assigned[i]` is the scene that alone names file i, or -1.
std::vector<int> assignToScenes(
    const std::vector<PackCandidate>& candidates, const std::vector<std::string>& scenes,
    const std::vector<std::string>& alsoNamed, std::vector<int>& users)
{
    std::unordered_map<std::string, std::size_t> byKey;
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        byKey[candidates[i].key] = i;
    }
    const auto endsWith = [](const std::string& key, const char* tail) {
        const std::string end(tail);
        return key.size() >= end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0;
    };
    const auto readBytes = [&](std::size_t index, std::vector<std::uint8_t>& bytes) {
        return readLoose(candidates[index].file, bytes);
    };
    // The strings of a file that can name others. Empty for a file that cannot.
    const auto stringsOf = [&](std::size_t index, std::vector<std::string>& out) {
        const std::string& key = candidates[index].key;
        std::vector<std::uint8_t> bytes;
        if (endsWith(key, ".json") || endsWith(key, ".mhpuppet") || endsWith(key, ".mhclip"))
        {
            nlohmann::json document;
            if (readBytes(index, bytes) && parseJsonBytes(bytes, document))
            {
                collectStrings(document, out);
            }
        }
        else if (endsWith(key, ".fnt"))
        {
            // A bitmap font names its pages as file="page.png".
            if (readBytes(index, bytes))
            {
                const std::string text(bytes.begin(), bytes.end());
                std::size_t at = 0;
                while ((at = text.find('"', at)) != std::string::npos)
                {
                    const std::size_t close = text.find('"', at + 1);
                    if (close == std::string::npos)
                    {
                        break;
                    }
                    out.push_back(text.substr(at + 1, close - at - 1));
                    at = close + 1;
                }
            }
        }
    };
    // The project's library: an id is every file its entry names.
    std::unordered_map<std::string, std::vector<std::size_t>> library;
    std::vector<std::string> projectStrings;
    const auto projectFound = byKey.find("project.json");
    if (projectFound != byKey.end())
    {
        nlohmann::json project;
        std::vector<std::uint8_t> bytes;
        if (readBytes(projectFound->second, bytes) && parseJsonBytes(bytes, project) && project.is_object())
        {
            if (project.contains("assets") && project["assets"].is_array())
            {
                for (const auto& asset : project["assets"])
                {
                    if (!asset.is_object() || !asset.contains("id") || !asset["id"].is_string())
                    {
                        continue;
                    }
                    const auto names = [&](const std::string& id, const std::string& text) {
                        std::vector<std::size_t>& files = library[id];
                        const std::string key = entryKey(text);
                        const auto file = byKey.find(key);
                        if (file != byKey.end())
                        {
                            files.push_back(file->second);
                        }
                        // A mesh with a virtualized form (VirtualMesh.h): the file beside it.
                        if (endsWith(key, ".mhmesh"))
                        {
                            const auto beside = byKey.find(key.substr(0, key.size() - 7) + ".mhvmesh");
                            if (beside != byKey.end())
                            {
                                files.push_back(beside->second);
                            }
                        }
                    };
                    std::vector<std::string> strings;
                    collectStrings(asset, strings);
                    const std::string id = asset["id"].get<std::string>();
                    library[id];
                    for (const std::string& text : strings)
                    {
                        names(id, text);
                    }
                    // A model imported in pieces: each piece is a mesh under its own id, and
                    // that id is what a scene and a prefab name.
                    if (asset.contains("parts") && asset["parts"].is_array())
                    {
                        for (const auto& part : asset["parts"])
                        {
                            if (part.is_object() && part.contains("meshId") && part["meshId"].is_string() &&
                                part.contains("meshFile") && part["meshFile"].is_string() &&
                                !part["meshId"].get<std::string>().empty())
                            {
                                names(part["meshId"].get<std::string>(), part["meshFile"].get<std::string>());
                            }
                        }
                    }
                }
            }
            // What the project names outside its library: the splash, an icon, a script.
            for (auto it = project.begin(); it != project.end(); ++it)
            {
                if (it.key() != "assets" && it.key() != "scenes" && it.key() != "startupScene")
                {
                    collectStrings(it.value(), projectStrings);
                }
            }
        }
    }

    // Everything reachable from some files and some strings.
    // A scene of the list that something else names (a menu, a door to the next level) is kept,
    // but what it names is its own: it is not read from there.
    std::vector<char> listedScene(candidates.size(), 0);
    for (const std::string& scene : scenes)
    {
        const auto found = byKey.find(entryKey(scene));
        if (found != byKey.end())
        {
            listedScene[found->second] = 1;
        }
    }
    const auto closure = [&](std::vector<std::size_t> pending, const std::vector<std::string>& seedStrings,
                             const std::vector<std::string>& pathStarts) {
        std::vector<char> seen(candidates.size(), 0);
        for (const std::size_t index : pending)
        {
            seen[index] = 1;
        }
        const auto reach = [&](std::size_t index) {
            if (!seen[index])
            {
                seen[index] = 1;
                if (!listedScene[index])
                {
                    pending.push_back(index);
                }
            }
        };
        const auto followOne = [&](const std::string& text, const std::string& folder) {
            if (text.empty() || text.size() > 512)
            {
                return;
            }
            const std::string plain = entryKey(text);
            // "prefabs/" + "../ui/sheet.png" is "ui/sheet.png": a document names a file from
            // its own folder, and may go up from it.
            const auto collapsed = [](std::string path) {
                for (std::size_t up = path.find("/../"); up != std::string::npos && up > 0; up = path.find("/../"))
                {
                    const std::size_t parent = path.rfind('/', up - 1);
                    const std::size_t from = parent == std::string::npos ? 0 : parent + 1;
                    path.erase(from, up + 4 - from);
                }
                return path;
            };
            for (const std::string& tried : {plain, collapsed(folder + plain), collapsed("ui/" + plain)})
            {
                // The last two: a material texture whose image was deleted once it had its
                // compressed copy (graphics.textureCompression) is still named as the image.
                for (const char* extension : {"", ".fnt", ".json", ".bc7s.dds", ".bc7l.dds"})
                {
                    const auto file = byKey.find(tried + extension);
                    if (file != byKey.end())
                    {
                        reach(file->second);
                    }
                }
                // A mesh named by its file brings its virtualized form, the file beside it.
                if (endsWith(tried, ".mhmesh"))
                {
                    const auto beside = byKey.find(tried.substr(0, tried.size() - 7) + ".mhvmesh");
                    if (beside != byKey.end())
                    {
                        reach(beside->second);
                    }
                }
            }
            const auto asset = library.find(text);
            if (asset != library.end())
            {
                for (const std::size_t named : asset->second)
                {
                    reach(named);
                }
            }
        };
        // A string may list several names: "a.mhclip, b.mhclip!" in a behaviour's field. It is
        // tried whole and by its parts, each without the spaces and marks around it.
        const auto follow = [&](const std::string& text, const std::string& folder) {
            followOne(text, folder);
            if (text.find_first_of(",;|\n") == std::string::npos)
            {
                return;
            }
            std::size_t begin = 0;
            while (begin <= text.size())
            {
                std::size_t end = text.find_first_of(",;|\n", begin);
                if (end == std::string::npos)
                {
                    end = text.size();
                }
                std::size_t first = begin;
                std::size_t last = end;
                const auto around = [](char c) {
                    return c == ' ' || c == '\t' || c == '\r' || c == '!' || c == '?' || c == '*' || c == '\'' || c == '"';
                };
                while (first < last && around(text[first]))
                {
                    ++first;
                }
                while (last > first && around(text[last - 1]))
                {
                    --last;
                }
                if (last > first)
                {
                    followOne(text.substr(first, last - first), folder);
                }
                begin = end + 1;
            }
        };
        for (const std::string& text : seedStrings)
        {
            follow(text, std::string());
        }
        // A string of the code that is the start of a path ("audio/sfx/", or
        // "prefabs/fx_" + name): the code builds the rest at run time, so every file
        // whose path starts with it is named.
        for (const std::string& text : pathStarts)
        {
            const std::string start = entryKey(text);
            if (start.size() < 4 || start.size() > 512 || start.find('/') == std::string::npos ||
                start.find_first_of(" \t\r\n") != std::string::npos)
            {
                continue;
            }
            for (std::size_t i = 0; i < candidates.size(); ++i)
            {
                if (candidates[i].key.compare(0, start.size(), start) == 0)
                {
                    reach(i);
                }
            }
        }
        while (!pending.empty())
        {
            const std::size_t index = pending.back();
            pending.pop_back();
            const std::string& key = candidates[index].key;
            // A texture's compressed copies sit beside it under its name plus a suffix.
            for (const char* suffix : {".bc7s.dds", ".bc7l.dds"})
            {
                const auto copy = byKey.find(key + suffix);
                if (copy != byKey.end())
                {
                    reach(copy->second);
                }
            }
            std::vector<std::string> strings;
            stringsOf(index, strings);
            const std::size_t slash = key.find_last_of('/');
            const std::string folder = slash == std::string::npos ? std::string() : key.substr(0, slash + 1);
            for (const std::string& text : strings)
            {
                follow(text, folder);
            }
        }
        return seen;
    };

    users.assign(candidates.size(), 0);
    std::vector<int> owner(candidates.size(), -1);
    for (std::size_t scene = 0; scene < scenes.size(); ++scene)
    {
        const auto sceneFound = byKey.find(entryKey(scenes[scene]));
        if (sceneFound == byKey.end())
        {
            continue;
        }
        const std::vector<char> seen = closure({sceneFound->second}, {}, {});
        for (std::size_t i = 0; i < candidates.size(); ++i)
        {
            if (seen[i])
            {
                ++users[i];
                owner[i] = static_cast<int>(scene);
            }
        }
    }
    // What belongs to no scene: the engine's own files and what they name, what project.json
    // names outside its library, and what the game's code names.
    {
        std::vector<std::size_t> seeds;
        for (std::size_t i = 0; i < candidates.size(); ++i)
        {
            if (engineReads(candidates[i].key))
            {
                seeds.push_back(i);
            }
        }
        std::vector<std::string> strings = projectStrings;
        strings.insert(strings.end(), alsoNamed.begin(), alsoNamed.end());
        const std::vector<char> seen = closure(seeds, strings, alsoNamed);
        for (std::size_t i = 0; i < candidates.size(); ++i)
        {
            if (seen[i])
            {
                users[i] += 2;
            }
        }
    }
    std::vector<int> assigned(candidates.size(), -1);
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        const std::string& key = candidates[i].key;
        bool isScene = key == "project.json";
        for (const std::string& scene : scenes)
        {
            isScene = isScene || key == entryKey(scene);
        }
        if (users[i] == 1 && !isScene)
        {
            assigned[i] = owner[i];
        }
    }
    return assigned;
}

// "levels/Cave 2.json" -> "scene-levels-cave-2.mhpack".
std::string scenePackName(const std::string& scene)
{
    std::string name = entryKey(scene);
    if (name.size() > 5 && name.compare(name.size() - 5, 5, ".json") == 0)
    {
        name.resize(name.size() - 5);
    }
    for (char& c : name)
    {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        if (!plain)
        {
            c = '-';
        }
    }
    return "scene-" + name + ".mhpack";
}

} // namespace

bool packFolder(const std::filesystem::path& folder, const std::filesystem::path& pack,
                const PackFolderOptions& options, PackFolderResult& result)
{
    result = PackFolderResult{};
    std::error_code ec;
    std::vector<std::filesystem::path> all;
    std::filesystem::recursive_directory_iterator it(
        folder, std::filesystem::directory_options::skip_permission_denied, ec);
    const std::filesystem::recursive_directory_iterator end;
    for (; !ec && it != end; it.increment(ec))
    {
        std::error_code entryEc;
        if (it->is_regular_file(entryEc))
        {
            all.push_back(it->path());
        }
    }
    if (ec)
    {
        result.error = "could not list " + pathToUtf8(folder);
        return false;
    }
    std::sort(all.begin(), all.end());
    const std::string packKey = keyOf(pack);
    const auto staysLoose = [&](const std::string& relative, const std::filesystem::path& file) {
        if (keyOf(file) == packKey)
        {
            return true;
        }
        const std::string key = entryKey(relative);
        for (const std::string& kept : options.keepLoose)
        {
            if (entryKey(kept) == key)
            {
                return true;
            }
        }
        if (options.packEverythingElse)
        {
            return false;
        }
        const auto endsWith = [&](const char* tail) {
            const std::string end(tail);
            return key.size() >= end.size() && key.compare(key.size() - end.size(), end.size(), end) == 0;
        };
        for (const char* tail : {".exe", ".dll", ".pdb", ".mhpack"})
        {
            if (endsWith(tail))
            {
                return true;
            }
        }
        if (key == "engine.json" || key == "build.json" || key.find("license") != std::string::npos ||
            key.find("licence") != std::string::npos)
        {
            return true;
        }
        return key.compare(0, 5, "docs/") == 0;
    };

    std::vector<PackCandidate> candidates;
    for (const std::filesystem::path& file : all)
    {
        std::string relative = pathToUtf8(std::filesystem::relative(file, folder, ec));
        std::replace(relative.begin(), relative.end(), '\\', '/');
        if (ec || relative.empty())
        {
            result.error = "could not place " + pathToUtf8(file);
            return false;
        }
        if (staysLoose(relative, file))
        {
            if (keyOf(file) != packKey)
            {
                result.loose.push_back(relative);
            }
            continue;
        }
        candidates.push_back({file, relative, entryKey(relative)});
    }

    // The scenes are the project's own list: for a pack per scene, and to tell what no scene
    // names.
    std::vector<std::string> scenes;
    std::string startupScene;
    {
        nlohmann::json project;
        std::vector<std::uint8_t> bytes;
        if (readLoose(folder / "project.json", bytes) && parseJsonBytes(bytes, project) && project.is_object())
        {
            if (project.contains("scenes") && project["scenes"].is_array())
            {
                for (const auto& scene : project["scenes"])
                {
                    if (scene.is_string() && !scene.get<std::string>().empty())
                    {
                        scenes.push_back(scene.get<std::string>());
                    }
                }
            }
            startupScene = project.value("startupScene", std::string());
        }
    }
    if (scenes.empty())
    {
        // A project with no list: its one scene is scene.json.
        for (const PackCandidate& candidate : candidates)
        {
            if (candidate.key == "scene.json")
            {
                scenes.push_back("scene.json");
            }
        }
    }
    std::vector<int> assigned(candidates.size(), -1);
    std::vector<int> users(candidates.size(), 0);
    if (!scenes.empty())
    {
        const std::vector<int> byScene = assignToScenes(candidates, scenes, options.alsoNamed, users);
        if (options.packPerScene && scenes.size() > 1)
        {
            assigned = byScene;
        }
    }


    // What nothing names is left out when asked: no scene, nothing of the engine's, nothing in
    // project.json outside its library, no string of the game's code, and not on the keep list.
    std::vector<char> leftOut(candidates.size(), 0);
    if (options.leaveOutUnnamed && !scenes.empty())
    {
        const auto kept = [&](const std::string& key) {
            for (const std::string& rule : options.keep)
            {
                std::string wanted = entryKey(rule);
                const bool prefix = !wanted.empty() && (wanted.back() == '/' || wanted.back() == '*');
                if (!wanted.empty() && wanted.back() == '*')
                {
                    wanted.pop_back();
                }
                if (prefix ? key.compare(0, wanted.size(), wanted) == 0 : key == wanted)
                {
                    return true;
                }
            }
            return false;
        };
        for (std::size_t i = 0; i < candidates.size(); ++i)
        {
            const std::string& key = candidates[i].key;
            if (users[i] == 0 && key != "project.json" && !kept(key))
            {
                leftOut[i] = 1;
            }
        }
    }

    // The shared pack is index 0; scene i is index i + 1, opened when it has a file.
    std::vector<std::unique_ptr<PackWriter>> writers(scenes.size() + 1);
    std::vector<std::filesystem::path> writerFiles(scenes.size() + 1);
    writerFiles[0] = pack;
    for (std::size_t scene = 0; scene < scenes.size(); ++scene)
    {
        writerFiles[scene + 1] = pack.parent_path() / pathFromUtf8(scenePackName(scenes[scene]));
    }
    const auto writerFor = [&](std::size_t index) -> PackWriter* {
        if (!writers[index])
        {
            writers[index] = std::make_unique<PackWriter>();
            writers[index]->setCompress(options.compress);
            if (!writers[index]->open(writerFiles[index]))
            {
                result.error = "could not write " + pathToUtf8(writerFiles[index]);
                return nullptr;
            }
        }
        return writers[index].get();
    };
    if (!writerFor(0))
    {
        return false;
    }
    for (std::size_t i = 0; i < candidates.size(); ++i)
    {
        const PackCandidate& candidate = candidates[i];
        if (leftOut[i])
        {
            std::error_code sizeEc;
            const std::uint64_t size = static_cast<std::uint64_t>(std::filesystem::file_size(candidate.file, sizeEc));
            result.leftOut.emplace_back(candidate.relative, sizeEc ? 0 : size);
            result.leftOutBytes += sizeEc ? 0 : size;
            continue;
        }
        std::vector<std::uint8_t> bytes;
        if (!readLoose(candidate.file, bytes))
        {
            result.error = "could not read " + candidate.relative;
            return false;
        }
        const std::string& key = candidate.key;
        if (options.binaryJson && key.size() > 5 && key.compare(key.size() - 5, 5, ".json") == 0)
        {
            // A file that is no document (or is one already in binary) goes in as it is.
            nlohmann::json document;
            if (!looksLikeBinaryJson(bytes) && parseJsonBytes(bytes, document) &&
                (document.is_object() || document.is_array()))
            {
                bytes = nlohmann::json::to_msgpack(document);
                ++result.binaryJson;
            }
        }
        if (!scenes.empty() && assigned[i] < 0)
        {
            // Why the shared pack is as large as it is.
            // The scenes themselves and project.json are neither.
            if (users[i] >= 2)
            {
                result.sharedBytes += bytes.size();
                ++result.sharedFiles;
            }
            else if (users[i] == 0 && key != "project.json")
            {
                result.unnamedBytes += bytes.size();
                ++result.unnamedFiles;
                result.unnamed.emplace_back(candidate.relative, static_cast<std::uint64_t>(bytes.size()));
            }
        }
        PackWriter* writer = writerFor(static_cast<std::size_t>(assigned[i] + 1));
        if (!writer)
        {
            return false;
        }
        if (!writer->add(candidate.relative, bytes.data(), bytes.size()))
        {
            result.error = "could not add " + candidate.relative + " (two files whose names differ only in case?)";
            return false;
        }
        ++result.packed;
    }
    // Which pack each scene's own files are in, for a player that fetches packs as it goes.
    nlohmann::json manifest = nlohmann::json::object();
    for (std::size_t scene = 0; scene < scenes.size(); ++scene)
    {
        if (writers[scene + 1])
        {
            const std::string name = scenePackName(scenes[scene]);
            manifest[entryKey(scenes[scene])] = name;
            PackFolderResult::ScenePack made;
            made.scene = scenes[scene];
            made.pack = name;
            made.startup = entryKey(scenes[scene]) == entryKey(startupScene);
            result.scenePacks.push_back(made);
        }
    }
    if (!manifest.empty())
    {
        const std::vector<std::uint8_t> bytes = options.binaryJson
            ? nlohmann::json::to_msgpack(manifest)
            : [&] {
                  const std::string text = manifest.dump(2);
                  return std::vector<std::uint8_t>(text.begin(), text.end());
              }();
        if (!writers[0]->add(kScenePacksManifest, bytes.data(), bytes.size()))
        {
            result.error = std::string("could not add ") + kScenePacksManifest;
            return false;
        }
    }
    for (std::size_t index = 0; index < writers.size(); ++index)
    {
        if (writers[index] && !writers[index]->finish())
        {
            result.error = "could not finish " + pathToUtf8(writerFiles[index]);
            return false;
        }
        if (writers[index])
        {
            const std::uint64_t bytes = static_cast<std::uint64_t>(std::filesystem::file_size(writerFiles[index], ec));
            result.packBytes += bytes;
            if (index > 0)
            {
                for (PackFolderResult::ScenePack& made : result.scenePacks)
                {
                    if (made.pack == scenePackName(scenes[index - 1]))
                    {
                        made.bytes = bytes;
                    }
                }
            }
        }
    }
    if (options.removePacked)
    {
        for (const PackCandidate& candidate : candidates)
        {
            std::filesystem::remove(candidate.file, ec);
        }
        // Deepest first: a folder is empty once its subfolders are gone.
        std::vector<std::filesystem::path> folders;
        std::filesystem::recursive_directory_iterator walk(
            folder, std::filesystem::directory_options::skip_permission_denied, ec);
        for (; !ec && walk != end; walk.increment(ec))
        {
            std::error_code entryEc;
            if (walk->is_directory(entryEc))
            {
                folders.push_back(walk->path());
            }
        }
        std::sort(folders.begin(), folders.end(), [](const std::filesystem::path& a, const std::filesystem::path& b) {
            return a.native().size() > b.native().size();
        });
        for (const std::filesystem::path& dir : folders)
        {
            std::error_code removeEc;
            if (std::filesystem::is_empty(dir, removeEc) && !removeEc)
            {
                std::filesystem::remove(dir, removeEc);
            }
        }
    }
    return true;
}

namespace
{
void (*g_scenePrepare)(const std::filesystem::path&) = nullptr;
}

void setScenePrepare(void (*hook)(const std::filesystem::path&))
{
    g_scenePrepare = hook;
}

void prepareScene(const std::filesystem::path& scene)
{
    if (g_scenePrepare)
    {
        g_scenePrepare(scene);
    }
}

std::string scenePackOf(const std::filesystem::path& scene)
{
    static bool read = false;
    static nlohmann::json manifest;
    if (!read)
    {
        read = true;
        if (readJsonFile(contentDir() / kScenePacksManifest, manifest) != JsonRead::Ok)
        {
            manifest = nlohmann::json::object();
        }
    }
    if (!manifest.is_object() || manifest.empty())
    {
        return {};
    }
    std::error_code ec;
    std::string key = pathToUtf8(std::filesystem::relative(scene, contentDir(), ec));
    if (ec || key.empty())
    {
        key = pathToUtf8(scene);
    }
    key = entryKey(key);
    if (!manifest.contains(key) || !manifest[key].is_string())
    {
        return {};
    }
    return manifest[key].get<std::string>();
}

} // namespace mh::files

namespace mh
{

bool looksLikeBinaryJson(const std::vector<std::uint8_t>& bytes)
{
    // MessagePack, for a document that is an object or an array: a map or an array marker.
    // Text starts with '{', '[', white space or a byte order mark, none of which is one.
    if (bytes.empty())
    {
        return false;
    }
    const std::uint8_t first = bytes[0];
    return (first >= 0x80 && first <= 0x9f) || (first >= 0xdc && first <= 0xdf);
}

bool parseJsonBytes(const std::vector<std::uint8_t>& bytes, nlohmann::json& out, std::string* error)
{
    try
    {
        if (looksLikeBinaryJson(bytes))
        {
            out = nlohmann::json::from_msgpack(bytes.begin(), bytes.end());
        }
        else
        {
            std::size_t begin = 0;
            if (bytes.size() >= 3 && bytes[0] == 0xef && bytes[1] == 0xbb && bytes[2] == 0xbf)
            {
                begin = 3;
            }
            out = nlohmann::json::parse(bytes.begin() + static_cast<std::ptrdiff_t>(begin), bytes.end());
        }
        return true;
    }
    catch (const std::exception& ex)
    {
        if (error)
        {
            *error = ex.what();
        }
        return false;
    }
}

nlohmann::json JsonFile::parse() const
{
    if (looksLikeBinaryJson(m_bytes))
    {
        return nlohmann::json::from_msgpack(m_bytes.begin(), m_bytes.end());
    }
    std::size_t begin = 0;
    if (m_bytes.size() >= 3 && m_bytes[0] == 0xef && m_bytes[1] == 0xbb && m_bytes[2] == 0xbf)
    {
        begin = 3;
    }
    return nlohmann::json::parse(m_bytes.begin() + static_cast<std::ptrdiff_t>(begin), m_bytes.end());
}

std::string JsonFile::text() const
{
    if (looksLikeBinaryJson(m_bytes))
    {
        return nlohmann::json::from_msgpack(m_bytes.begin(), m_bytes.end()).dump();
    }
    return std::string(reinterpret_cast<const char*>(m_bytes.data()), m_bytes.size());
}

JsonRead readJsonFile(const std::filesystem::path& path, nlohmann::json& out, std::string* error)
{
    std::vector<std::uint8_t> bytes;
    if (!files::read(path, bytes))
    {
        return JsonRead::Missing;
    }
    return parseJsonBytes(bytes, out, error) ? JsonRead::Ok : JsonRead::Invalid;
}

} // namespace mh
