#include "MostlyHarmless/VirtualMesh.h"

#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <mutex>

namespace mh
{

// The file of a mesh whose pages are read as they are asked for. Only so many are open at a
// time (kVirtualOpenFiles): a process has a few hundred streams for everything it reads, and
// a scene may draw more meshes than that. One that was closed is opened again when a page
// of it is asked for.
struct VirtualPageFile
{
    ~VirtualPageFile();
    files::Section section;
    files::SectionReader reader;
    // Where the pages start in the section.
    std::uint64_t pagesAt = 0;
    // When it was last read, on the clock every file shares.
    std::uint64_t used = 0;
    // A file of version 2: the last word of a vertex is the bitangent's sign alone.
    bool plainHanded = false;
};

namespace
{

// 'M' 'H' 'V' 'M'
constexpr std::uint32_t kMagic = 0x4D56484Du;
// 3: a vertex's last word holds its colour with the bitangent's sign (packVirtualShade).
// 2, still read: that word is the sign as a float, 1 or -1, and the vertex is white.
constexpr std::uint32_t kVersion = 3;
constexpr std::uint32_t kVersionPlainHanded = 2;

static_assert(sizeof(VirtualVertex) == 48, "a virtual vertex is twelve words");

bool knownVersion(std::uint32_t version)
{
    return version == kVersion || version == kVersionPlainHanded;
}

// The vertices of a file of version 2, as this version has them: white.
void shadePlainHanded(std::vector<VirtualVertex>& vertices)
{
    for (VirtualVertex& vertex : vertices)
    {
        vertex.shade = packVirtualShade((vertex.shade >> 31) != 0u ? -1.f : 1.f, {1.f, 1.f, 1.f});
    }
}
static_assert(sizeof(VirtualCluster) == 80, "a virtual cluster is 80 bytes on the GPU");
static_assert(sizeof(VirtualPage) == 32, "a page's record is 32 bytes in the file");

struct Header
{
    std::uint32_t magic;
    std::uint32_t version;
    std::uint32_t flags;
    std::uint32_t sourceTriangles;
    std::uint32_t materialCount;
    std::uint32_t clusterCount;
    std::uint32_t pageCount;
    // Of every page together.
    std::uint32_t vertexCount;
    std::uint32_t clusterVertexCount;
    std::uint32_t triangleCount;
    std::uint32_t proxyVertexCount;
    std::uint32_t proxyIndexCount;
    std::uint32_t proxySubMeshCount;
    // How many bytes the material names take, padded to four.
    std::uint32_t materialBytes;
    float boundsMin[3];
    float boundsMax[3];
    // The error of the coarse form.
    float proxyError;
    std::uint32_t reserved;
};
static_assert(sizeof(Header) == 88, "the header of a .mhvmesh is 88 bytes");

struct ProxyRange
{
    std::uint32_t material;
    std::uint32_t indexOffset;
    std::uint32_t indexCount;
};

template <typename T>
void append(std::vector<std::uint8_t>& file, const T* items, std::size_t count)
{
    if (count > 0)
    {
        const std::size_t at = file.size();
        file.resize(at + count * sizeof(T));
        std::memcpy(file.data() + at, items, count * sizeof(T));
    }
}

template <typename T>
void append(std::vector<std::uint8_t>& file, const std::vector<T>& items)
{
    append(file, items.data(), items.size());
}

// count items from bytes at at, which moves past them. add puts them after what out has.
template <typename T>
bool take(const std::vector<std::uint8_t>& bytes, std::size_t& at, std::uint64_t count, std::vector<T>& out, bool add = false)
{
    const std::uint64_t size = count * sizeof(T);
    if (size > bytes.size() - at)
    {
        return false;
    }
    const std::size_t had = add ? out.size() : 0;
    out.resize(had + static_cast<std::size_t>(count));
    if (count > 0)
    {
        std::memcpy(out.data() + had, bytes.data() + at, static_cast<std::size_t>(size));
    }
    at += static_cast<std::size_t>(size);
    return true;
}

// What a page takes in the file: its vertices, then its clusters' vertices, then its triangles.
std::uint64_t pageBytes(const VirtualPage& page)
{
    return static_cast<std::uint64_t>(page.vertexCount) * sizeof(VirtualVertex) +
           (static_cast<std::uint64_t>(page.clusterVertexCount) + page.triangleCount) * sizeof(std::uint32_t);
}

// Where a page starts among the pages' bytes: they come in order, and so do their ranges.
std::uint64_t pageStart(const VirtualPage& page)
{
    return static_cast<std::uint64_t>(page.vertexFirst) * sizeof(VirtualVertex) +
           (static_cast<std::uint64_t>(page.clusterVertexFirst) + page.triangleFirst) * sizeof(std::uint32_t);
}

// How many bytes of a file come before its pages, from its header alone.
std::uint64_t frontBytes(const Header& header)
{
    return sizeof(Header) + header.materialBytes +
           static_cast<std::uint64_t>(header.clusterCount) * (sizeof(VirtualCluster) + sizeof(std::uint32_t)) +
           static_cast<std::uint64_t>(header.pageCount) * sizeof(VirtualPage) +
           static_cast<std::uint64_t>(header.proxyVertexCount) * sizeof(VirtualVertex) +
           static_cast<std::uint64_t>(header.proxyIndexCount) * sizeof(std::uint32_t) +
           static_cast<std::uint64_t>(header.proxySubMeshCount) * sizeof(ProxyRange);
}

// The part of a file before its pages, from bytes that hold at least that part. at is left
// where the pages start. False, with a line in the log.
bool parseFront(const std::vector<std::uint8_t>& bytes, std::size_t& at, VirtualMeshData& out, Header& header)
{
    out = {};
    header = {};
    if (bytes.size() < sizeof(Header))
    {
        logError("MHVM file is shorter than its header");
        return false;
    }
    std::memcpy(&header, bytes.data(), sizeof(Header));
    if (header.magic != kMagic || !knownVersion(header.version))
    {
        logError("MHVM file has another magic or version (%u): the mesh has to be cooked again", header.version);
        return false;
    }
    at = sizeof(Header);
    if (header.materialBytes > bytes.size() - at)
    {
        logError("MHVM file is cut short");
        return false;
    }
    {
        std::size_t name = at;
        const std::size_t end = at + header.materialBytes;
        for (std::uint32_t i = 0; i < header.materialCount; ++i)
        {
            if (name + 2 > end)
            {
                logError("MHVM material names are cut short");
                return false;
            }
            const std::size_t length = bytes[name] | (static_cast<std::size_t>(bytes[name + 1]) << 8);
            name += 2;
            if (length > end - name)
            {
                logError("MHVM material names are cut short");
                return false;
            }
            out.materials.emplace_back(reinterpret_cast<const char*>(bytes.data() + name), length);
            name += length;
        }
        at = end;
    }
    std::vector<ProxyRange> ranges;
    if (!take(bytes, at, header.clusterCount, out.clusters) || !take(bytes, at, header.clusterCount, out.clusterSource) ||
        !take(bytes, at, header.pageCount, out.pages) || !take(bytes, at, header.proxyVertexCount, out.proxyVertices) ||
        !take(bytes, at, header.proxyIndexCount, out.proxyIndices) || !take(bytes, at, header.proxySubMeshCount, ranges))
    {
        logError("MHVM file is cut short");
        out = {};
        return false;
    }
    for (const ProxyRange& range : ranges)
    {
        if (range.material >= out.materials.size())
        {
            logError("MHVM coarse form names a material the mesh does not have");
            out = {};
            return false;
        }
        SubMesh subMesh;
        subMesh.material = out.materials[range.material];
        subMesh.indexOffset = range.indexOffset;
        subMesh.indexCount = range.indexCount;
        out.proxySubMeshes.push_back(subMesh);
    }
    if (header.version == kVersionPlainHanded)
    {
        shadePlainHanded(out.proxyVertices);
    }
    out.sourceTriangles = header.sourceTriangles;
    out.proxyError = std::isfinite(header.proxyError) && header.proxyError > 0.f ? header.proxyError : 0.f;
    out.bounds.min = {header.boundsMin[0], header.boundsMin[1], header.boundsMin[2]};
    out.bounds.max = {header.boundsMax[0], header.boundsMax[1], header.boundsMax[2]};
    out.bounds.empty = out.clusters.empty();
    return true;
}

// A page's own vertices and links hold together: every place names a vertex of the page, and
// every triangle a vertex of its cluster.
bool checkPage(const VirtualMeshData& data, std::uint32_t index, const VirtualPageData& page)
{
    const VirtualPage& record = data.pages[index];
    for (const std::uint32_t place : page.clusterVertices)
    {
        if (place >= record.vertexCount)
        {
            return false;
        }
    }
    for (std::uint32_t c = 0; c < record.clusterCount; ++c)
    {
        const VirtualCluster& cluster = data.clusters[record.clusterFirst + c];
        for (std::uint32_t t = 0; t < cluster.triangleCount; ++t)
        {
            const std::uint32_t triangle = page.triangles[cluster.triangleOffset - record.triangleFirst + t];
            if ((triangle & 0xFFu) >= cluster.vertexCount || ((triangle >> 8) & 0xFFu) >= cluster.vertexCount ||
                ((triangle >> 16) & 0xFFu) >= cluster.vertexCount)
            {
                return false;
            }
        }
    }
    return true;
}

// How large an error is seen from eye: over the distance to the near side of the sphere.
float seenError(const float sphere[4], float error, const vector3& eye, float scale, float nearest)
{
    if (error >= kVirtualNoParent)
    {
        return kVirtualNoParent;
    }
    const float dx = sphere[0] - eye.x;
    const float dy = sphere[1] - eye.y;
    const float dz = sphere[2] - eye.z;
    const float distance = std::sqrt(dx * dx + dy * dy + dz * dz) - sphere[3];
    return error * scale / std::max(distance, nearest);
}

} // namespace

std::uint32_t packVirtualShade(float bitangentSign, const vector3& color)
{
    const auto channel = [](float value) {
        // Not a number counts as 0.
        const float held = value > 0.f ? std::min(value, 1.f) : 0.f;
        return static_cast<std::uint32_t>(std::lround(std::sqrt(held) * 1023.f)) & 1023u;
    };
    std::uint32_t shade = channel(color.x) | (channel(color.y) << 10) | (channel(color.z) << 20);
    if ((shade & 0x20000000u) == 0u)
    {
        shade |= 0x40000000u;
    }
    return bitangentSign < 0.f ? shade | 0x80000000u : shade;
}

void unpackVirtualShade(std::uint32_t shade, float& bitangentSign, vector3& color)
{
    bitangentSign = (shade >> 31) != 0u ? -1.f : 1.f;
    const auto channel = [shade](int shift) {
        const float root = static_cast<float>((shade >> shift) & 1023u) / 1023.f;
        return root * root;
    };
    color = {channel(0), channel(10), channel(20)};
}

bool writeVirtualMesh(const VirtualMeshData& data, const std::filesystem::path& path)
{
    std::string why;
    if (data.file || !checkVirtualMesh(data, why))
    {
        logError("MHVM writer: %s", data.file ? "the mesh's pages are in a file, not in memory" : why.c_str());
        return false;
    }
    std::vector<std::uint8_t> names;
    for (const std::string& material : data.materials)
    {
        const std::uint16_t length = static_cast<std::uint16_t>(std::min<std::size_t>(material.size(), 0xFFFFu));
        names.push_back(static_cast<std::uint8_t>(length & 0xFFu));
        names.push_back(static_cast<std::uint8_t>(length >> 8));
        names.insert(names.end(), material.begin(), material.begin() + length);
    }
    names.resize((names.size() + 3u) & ~static_cast<std::size_t>(3u), 0);

    // A material's range of the coarse form is kept by the material's place, not its name.
    std::vector<ProxyRange> ranges;
    for (const SubMesh& subMesh : data.proxySubMeshes)
    {
        const auto found = std::find(data.materials.begin(), data.materials.end(), subMesh.material);
        ProxyRange range;
        range.material = static_cast<std::uint32_t>(found - data.materials.begin());
        range.indexOffset = subMesh.indexOffset;
        range.indexCount = subMesh.indexCount;
        ranges.push_back(range);
    }

    Header header{};
    header.magic = kMagic;
    header.version = kVersion;
    header.sourceTriangles = data.sourceTriangles;
    header.materialCount = static_cast<std::uint32_t>(data.materials.size());
    header.clusterCount = static_cast<std::uint32_t>(data.clusters.size());
    header.pageCount = static_cast<std::uint32_t>(data.pages.size());
    header.vertexCount = static_cast<std::uint32_t>(data.vertices.size());
    header.clusterVertexCount = static_cast<std::uint32_t>(data.clusterVertices.size());
    header.triangleCount = static_cast<std::uint32_t>(data.triangles.size());
    header.proxyVertexCount = static_cast<std::uint32_t>(data.proxyVertices.size());
    header.proxyIndexCount = static_cast<std::uint32_t>(data.proxyIndices.size());
    header.proxySubMeshCount = static_cast<std::uint32_t>(ranges.size());
    header.materialBytes = static_cast<std::uint32_t>(names.size());
    header.boundsMin[0] = data.bounds.min.x;
    header.boundsMin[1] = data.bounds.min.y;
    header.boundsMin[2] = data.bounds.min.z;
    header.boundsMax[0] = data.bounds.max.x;
    header.boundsMax[1] = data.bounds.max.y;
    header.boundsMax[2] = data.bounds.max.z;
    header.proxyError = data.proxyError;

    std::vector<std::uint8_t> file(sizeof(Header));
    std::memcpy(file.data(), &header, sizeof(Header));
    append(file, names);
    append(file, data.clusters);
    append(file, data.clusterSource);
    append(file, data.pages);
    append(file, data.proxyVertices);
    append(file, data.proxyIndices);
    append(file, ranges);
    // Then each page whole, so that one page is one read.
    for (const VirtualPage& page : data.pages)
    {
        append(file, data.vertices.data() + page.vertexFirst, page.vertexCount);
        append(file, data.clusterVertices.data() + page.clusterVertexFirst, page.clusterVertexCount);
        append(file, data.triangles.data() + page.triangleFirst, page.triangleCount);
    }

    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    if (!out)
    {
        logError("MHVM writer could not open %s", pathToUtf8(path).c_str());
        return false;
    }
    out.write(reinterpret_cast<const char*>(file.data()), static_cast<std::streamsize>(file.size()));
    return static_cast<bool>(out);
}

bool parseVirtualMesh(const std::vector<std::uint8_t>& bytes, VirtualMeshData& out)
{
    Header header{};
    std::size_t at = 0;
    if (!parseFront(bytes, at, out, header))
    {
        return false;
    }
    bool whole = true;
    for (const VirtualPage& page : out.pages)
    {
        whole = whole && take(bytes, at, page.vertexCount, out.vertices, true) &&
                take(bytes, at, page.clusterVertexCount, out.clusterVertices, true) &&
                take(bytes, at, page.triangleCount, out.triangles, true);
    }
    if (!whole || out.vertices.size() != header.vertexCount || out.clusterVertices.size() != header.clusterVertexCount ||
        out.triangles.size() != header.triangleCount)
    {
        logError("MHVM file is cut short");
        out = {};
        return false;
    }
    if (header.version == kVersionPlainHanded)
    {
        shadePlainHanded(out.vertices);
    }
    std::string why;
    if (!checkVirtualMesh(out, why))
    {
        logError("MHVM file: %s", why.c_str());
        out = {};
        return false;
    }
    return true;
}

bool readVirtualMesh(const std::filesystem::path& path, VirtualMeshData& out)
{
    std::vector<std::uint8_t> bytes;
    if (!files::read(path, bytes))
    {
        out = {};
        logError("MHVM file not found: %s", pathToUtf8(path).c_str());
        return false;
    }
    return parseVirtualMesh(bytes, out);
}

namespace
{

// The files whose reader is open, and the clock that says which was read longest ago.
std::mutex g_openMutex;
std::vector<VirtualPageFile*> g_open;
std::uint64_t g_openClock = 0;

// Makes the file ready to be read, closing the one read longest ago when as many as may be
// are open. With g_openMutex held.
bool readyToRead(VirtualPageFile& file)
{
    file.used = ++g_openClock;
    if (file.reader.isOpen())
    {
        return true;
    }
    while (g_open.size() >= kVirtualOpenFiles)
    {
        const auto oldest = std::min_element(
            g_open.begin(), g_open.end(), [](const VirtualPageFile* a, const VirtualPageFile* b) { return a->used < b->used; });
        (*oldest)->reader.close();
        g_open.erase(oldest);
    }
    if (!file.reader.open(file.section))
    {
        return false;
    }
    g_open.push_back(&file);
    return true;
}

} // namespace

VirtualPageFile::~VirtualPageFile()
{
    std::lock_guard<std::mutex> lock(g_openMutex);
    g_open.erase(std::remove(g_open.begin(), g_open.end(), this), g_open.end());
}

std::size_t openVirtualPageFiles()
{
    std::lock_guard<std::mutex> lock(g_openMutex);
    return g_open.size();
}

bool openVirtualMesh(const std::filesystem::path& path, VirtualMeshData& out)
{
    out = {};
    files::Section section;
    auto file = std::make_shared<VirtualPageFile>();
    std::lock_guard<std::mutex> lock(g_openMutex);
    if (files::section(path, section))
    {
        file->section = section;
    }
    if (file->section.file.empty() || !readyToRead(*file))
    {
        // Not a file that can be read a part at a time: all of it, then.
        return readVirtualMesh(path, out);
    }
    std::vector<std::uint8_t> front(sizeof(Header));
    Header header{};
    if (file->reader.read(front.data(), front.size()) != front.size())
    {
        logError("MHVM file is shorter than its header: %s", pathToUtf8(path).c_str());
        return false;
    }
    std::memcpy(&header, front.data(), sizeof(Header));
    const std::uint64_t before = frontBytes(header);
    if (header.magic != kMagic || !knownVersion(header.version) || before > section.size)
    {
        logError(
            "MHVM file has another magic or version (%u), or is cut short; the mesh has to be cooked again: %s", header.version,
            pathToUtf8(path).c_str());
        return false;
    }
    front.resize(static_cast<std::size_t>(before));
    const std::size_t rest = front.size() - sizeof(Header);
    std::size_t at = 0;
    if (file->reader.read(front.data() + sizeof(Header), rest) != rest || !parseFront(front, at, out, header))
    {
        logError("MHVM file could not be read: %s", pathToUtf8(path).c_str());
        out = {};
        return false;
    }
    out.file = file;
    std::uint64_t pagesEnd = 0;
    for (const VirtualPage& page : out.pages)
    {
        pagesEnd = std::max(pagesEnd, pageStart(page) + pageBytes(page));
    }
    std::string why;
    if (!checkVirtualMesh(out, why) || before + pagesEnd > section.size)
    {
        logError("MHVM file %s: %s", pathToUtf8(path).c_str(), why.empty() ? "its pages run past its end" : why.c_str());
        out = {};
        return false;
    }
    file->pagesAt = before;
    file->plainHanded = header.version == kVersionPlainHanded;
    return true;
}

bool readVirtualPage(const VirtualMeshData& data, std::uint32_t index, VirtualPageData& out)
{
    out.vertices.clear();
    out.clusterVertices.clear();
    out.triangles.clear();
    if (index >= data.pages.size())
    {
        return false;
    }
    const VirtualPage& page = data.pages[index];
    if (!data.file)
    {
        if (static_cast<std::uint64_t>(page.vertexFirst) + page.vertexCount > data.vertices.size() ||
            static_cast<std::uint64_t>(page.clusterVertexFirst) + page.clusterVertexCount > data.clusterVertices.size() ||
            static_cast<std::uint64_t>(page.triangleFirst) + page.triangleCount > data.triangles.size())
        {
            return false;
        }
        out.vertices.assign(data.vertices.begin() + page.vertexFirst, data.vertices.begin() + page.vertexFirst + page.vertexCount);
        out.clusterVertices.assign(
            data.clusterVertices.begin() + page.clusterVertexFirst,
            data.clusterVertices.begin() + page.clusterVertexFirst + page.clusterVertexCount);
        out.triangles.assign(data.triangles.begin() + page.triangleFirst, data.triangles.begin() + page.triangleFirst + page.triangleCount);
    }
    else
    {
        VirtualPageFile& file = *data.file;
        out.vertices.resize(page.vertexCount);
        out.clusterVertices.resize(page.clusterVertexCount);
        out.triangles.resize(page.triangleCount);
        const std::size_t vertexBytes = out.vertices.size() * sizeof(VirtualVertex);
        const std::size_t placeBytes = out.clusterVertices.size() * sizeof(std::uint32_t);
        const std::size_t triangleBytes = out.triangles.size() * sizeof(std::uint32_t);
        // Held to the end of the read: another file's read may not close this one under it.
        std::lock_guard<std::mutex> lock(g_openMutex);
        if (!readyToRead(file) || !file.reader.seek(file.pagesAt + pageStart(page)) ||
            file.reader.read(out.vertices.data(), vertexBytes) != vertexBytes ||
            file.reader.read(out.clusterVertices.data(), placeBytes) != placeBytes ||
            file.reader.read(out.triangles.data(), triangleBytes) != triangleBytes)
        {
            out = {};
            return false;
        }
        if (file.plainHanded)
        {
            shadePlainHanded(out.vertices);
        }
    }
    // In the arrays a cluster's vertices are counted from the first page's; here from this one's.
    for (std::uint32_t& place : out.clusterVertices)
    {
        place -= page.vertexFirst;
    }
    if (!checkPage(data, index, out))
    {
        out = {};
        return false;
    }
    return true;
}

void linkVirtualPages(const VirtualMeshData& data, VirtualPageLinks& out)
{
    out = {};
    const std::size_t pageCount = data.pages.size();
    out.pageOf.assign(data.clusters.size(), 0u);
    for (std::size_t p = 0; p < pageCount; ++p)
    {
        const VirtualPage& page = data.pages[p];
        for (std::uint32_t c = 0; c < page.clusterCount && page.clusterFirst + c < out.pageOf.size(); ++c)
        {
            out.pageOf[page.clusterFirst + c] = static_cast<std::uint32_t>(p);
        }
    }
    // The clusters that replace each page's, counted and then put in their places.
    const std::size_t sourced = std::min(data.clusters.size(), data.clusterSource.size());
    out.replacingFirst.assign(pageCount + 1, 0u);
    for (std::size_t c = 0; c < sourced; ++c)
    {
        if (data.clusterSource[c] < pageCount)
        {
            ++out.replacingFirst[data.clusterSource[c] + 1];
        }
    }
    for (std::size_t p = 0; p < pageCount; ++p)
    {
        out.replacingFirst[p + 1] += out.replacingFirst[p];
    }
    out.replacing.resize(out.replacingFirst[pageCount]);
    std::vector<std::uint32_t> next(out.replacingFirst.begin(), out.replacingFirst.end() - 1);
    for (std::size_t c = 0; c < sourced; ++c)
    {
        if (data.clusterSource[c] < pageCount)
        {
            out.replacing[next[data.clusterSource[c]]++] = static_cast<std::uint32_t>(c);
        }
    }
    // A page's parents: the pages of those clusters, each once.
    out.parentFirst.assign(pageCount + 1, 0u);
    for (std::size_t p = 0; p < pageCount; ++p)
    {
        const std::ptrdiff_t first = static_cast<std::ptrdiff_t>(out.parents.size());
        for (std::uint32_t r = out.replacingFirst[p]; r < out.replacingFirst[p + 1]; ++r)
        {
            const std::uint32_t parent = out.pageOf[out.replacing[r]];
            if (parent != p && std::find(out.parents.begin() + first, out.parents.end(), parent) == out.parents.end())
            {
                out.parents.push_back(parent);
            }
        }
        out.parentFirst[p + 1] = static_cast<std::uint32_t>(out.parents.size());
    }
}

void selectVirtualClusters(const VirtualMeshData& data, float maxError, std::vector<std::uint32_t>& out)
{
    out.clear();
    for (std::size_t i = 0; i < data.clusters.size(); ++i)
    {
        const VirtualCluster& cluster = data.clusters[i];
        if (cluster.lodError <= maxError && cluster.parentError > maxError)
        {
            out.push_back(static_cast<std::uint32_t>(i));
        }
    }
}

void selectVirtualClusters(const VirtualMeshData& data, const vector3& eye, float scale, float nearest, float maxError,
                           std::vector<std::uint32_t>& out)
{
    out.clear();
    for (std::size_t i = 0; i < data.clusters.size(); ++i)
    {
        const VirtualCluster& cluster = data.clusters[i];
        if (seenError(cluster.lodBounds, cluster.lodError, eye, scale, nearest) <= maxError &&
            seenError(cluster.parentBounds, cluster.parentError, eye, scale, nearest) > maxError)
        {
            out.push_back(static_cast<std::uint32_t>(i));
        }
    }
}

void selectVirtualClusters(const VirtualMeshData& data, const vector3& eye, float scale, float nearest, float maxError,
                           const std::vector<unsigned char>& present, std::vector<std::uint32_t>& out, std::vector<unsigned char>* wanted)
{
    out.clear();
    if (wanted)
    {
        wanted->assign(data.pages.size(), 0);
    }
    const auto there = [&present](std::size_t page) { return page < present.size() && present[page] != 0; };
    for (std::size_t p = 0; p < data.pages.size(); ++p)
    {
        const VirtualPage& page = data.pages[p];
        for (std::uint32_t c = 0; c < page.clusterCount; ++c)
        {
            const std::uint32_t index = page.clusterFirst + c;
            const VirtualCluster& cluster = data.clusters[index];
            if (seenError(cluster.parentBounds, cluster.parentError, eye, scale, nearest) <= maxError)
            {
                continue;
            }
            const bool fine = seenError(cluster.lodBounds, cluster.lodError, eye, scale, nearest) <= maxError;
            const std::uint32_t source = index < data.clusterSource.size() ? data.clusterSource[index] : kVirtualNoPage;
            // In place of a finer form that is not there.
            const bool standsIn = source != kVirtualNoPage && !there(source);
            if (fine && wanted)
            {
                (*wanted)[p] = 1;
            }
            if (there(p) && (fine || standsIn))
            {
                out.push_back(index);
            }
        }
    }
}

bool buildVirtualProxyMesh(const VirtualMeshData& data, Mesh& out)
{
    if (data.proxyIndices.size() < 3 || data.proxyVertices.empty())
    {
        return false;
    }
    std::vector<Vertex> vertices;
    vertices.reserve(data.proxyVertices.size());
    for (const VirtualVertex& from : data.proxyVertices)
    {
        Vertex vertex;
        vertex.position = {from.position[0], from.position[1], from.position[2]};
        vertex.texCoord = {from.uv[0], from.uv[1]};
        vertex.normal = {from.normal[0], from.normal[1], from.normal[2]};
        vertex.tangent = {from.tangent[0], from.tangent[1], from.tangent[2]};
        unpackVirtualShade(from.shade, vertex.bitangentSign, vertex.color);
        vertices.push_back(vertex);
    }
    for (const std::uint32_t index : data.proxyIndices)
    {
        if (index >= vertices.size())
        {
            return false;
        }
    }
    std::vector<std::uint32_t> indices = data.proxyIndices;
    const std::size_t indexCount = indices.size();
    out.setVertices(std::move(vertices));
    out.setIndices(std::move(indices));
    for (const SubMesh& part : data.proxySubMeshes)
    {
        if (part.indexCount > 0 && part.indexOffset <= indexCount && part.indexCount <= indexCount - part.indexOffset)
        {
            out.addSubMesh(part);
        }
    }
    return true;
}

bool checkVirtualMesh(const VirtualMeshData& data, std::string& why)
{
    why.clear();
    const bool inMemory = !data.file;
    // The pages: one after another over the clusters and over the three arrays.
    if (data.pages.empty() || data.clusterSource.size() != data.clusters.size())
    {
        why = "the mesh has no pages, or not a source for each cluster";
        return false;
    }
    VirtualPage expected;
    for (std::size_t p = 0; p < data.pages.size(); ++p)
    {
        const VirtualPage& page = data.pages[p];
        if (page.clusterFirst != expected.clusterFirst || page.vertexFirst != expected.vertexFirst ||
            page.clusterVertexFirst != expected.clusterVertexFirst || page.triangleFirst != expected.triangleFirst || page.clusterCount == 0)
        {
            why = "page " + std::to_string(p) + " is empty or does not follow the one before it";
            return false;
        }
        const std::uint64_t clusterEnd = static_cast<std::uint64_t>(page.clusterFirst) + page.clusterCount;
        const std::uint64_t vertexEnd = static_cast<std::uint64_t>(page.vertexFirst) + page.vertexCount;
        const std::uint64_t placeEnd = static_cast<std::uint64_t>(page.clusterVertexFirst) + page.clusterVertexCount;
        const std::uint64_t triangleEnd = static_cast<std::uint64_t>(page.triangleFirst) + page.triangleCount;
        if (clusterEnd > data.clusters.size() || vertexEnd > 0xFFFFFFFFull || placeEnd > 0xFFFFFFFFull || triangleEnd > 0xFFFFFFFFull ||
            (inMemory && (vertexEnd > data.vertices.size() || placeEnd > data.clusterVertices.size() || triangleEnd > data.triangles.size())))
        {
            why = "page " + std::to_string(p) + " runs past the end of its arrays";
            return false;
        }
        expected.clusterFirst = static_cast<std::uint32_t>(clusterEnd);
        expected.vertexFirst = static_cast<std::uint32_t>(vertexEnd);
        expected.clusterVertexFirst = static_cast<std::uint32_t>(placeEnd);
        expected.triangleFirst = static_cast<std::uint32_t>(triangleEnd);
        for (std::uint32_t c = 0; c < page.clusterCount; ++c)
        {
            const std::uint32_t index = page.clusterFirst + c;
            const VirtualCluster& cluster = data.clusters[index];
            if (cluster.vertexOffset < page.clusterVertexFirst ||
                static_cast<std::uint64_t>(cluster.vertexOffset) + cluster.vertexCount > placeEnd ||
                cluster.triangleOffset < page.triangleFirst ||
                static_cast<std::uint64_t>(cluster.triangleOffset) + cluster.triangleCount > triangleEnd)
            {
                why = "cluster " + std::to_string(index) + " is not within its page";
                return false;
            }
            // Page 0 is what nothing replaces, and only that.
            if ((cluster.parentError >= kVirtualNoParent) != (p == 0))
            {
                why = "cluster " + std::to_string(index) + " is in the wrong page for its parent";
                return false;
            }
            const std::uint32_t source = data.clusterSource[index];
            if (source != kVirtualNoPage && (source >= data.pages.size() || source == p))
            {
                why = "cluster " + std::to_string(index) + " replaces a page the mesh does not have";
                return false;
            }
        }
    }
    if (expected.clusterFirst != data.clusters.size() ||
        (inMemory && (expected.vertexFirst != data.vertices.size() || expected.clusterVertexFirst != data.clusterVertices.size() ||
                      expected.triangleFirst != data.triangles.size())))
    {
        why = "the pages do not cover the mesh";
        return false;
    }
    VirtualPageLinks links;
    linkVirtualPages(data, links);
    for (std::size_t i = 0; i < data.clusters.size(); ++i)
    {
        const VirtualCluster& cluster = data.clusters[i];
        const std::string name = "cluster " + std::to_string(i);
        if (cluster.triangleCount == 0 || cluster.triangleCount > kVirtualClusterTriangles || cluster.vertexCount < 3 ||
            cluster.vertexCount > kVirtualClusterVertices)
        {
            why = name + " is empty or over its limits";
            return false;
        }
        if (cluster.material >= data.materials.size())
        {
            why = name + " names a material the mesh does not have";
            return false;
        }
        if (inMemory)
        {
            const VirtualPage& page = data.pages[links.pageOf[i]];
            for (std::uint32_t v = 0; v < cluster.vertexCount; ++v)
            {
                const std::uint32_t vertex = data.clusterVertices[cluster.vertexOffset + v];
                if (vertex < page.vertexFirst || vertex - page.vertexFirst >= page.vertexCount)
                {
                    why = name + " names a vertex its page does not have";
                    return false;
                }
            }
            for (std::uint32_t t = 0; t < cluster.triangleCount; ++t)
            {
                const std::uint32_t triangle = data.triangles[cluster.triangleOffset + t];
                if ((triangle & 0xFFu) >= cluster.vertexCount || ((triangle >> 8) & 0xFFu) >= cluster.vertexCount ||
                    ((triangle >> 16) & 0xFFu) >= cluster.vertexCount)
                {
                    why = name + " has a triangle that names a vertex it does not have";
                    return false;
                }
            }
        }
        if (!(cluster.lodError >= 0.f) || !(cluster.parentError >= cluster.lodError))
        {
            why = name + " has an error that falls toward the root";
            return false;
        }
        if (cluster.parentError < kVirtualNoParent)
        {
            // The parent's sphere holds this one's, so that the parent's error is never
            // seen smaller than this one's.
            const float dx = cluster.parentBounds[0] - cluster.lodBounds[0];
            const float dy = cluster.parentBounds[1] - cluster.lodBounds[1];
            const float dz = cluster.parentBounds[2] - cluster.lodBounds[2];
            const float apart = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (apart + cluster.lodBounds[3] > cluster.parentBounds[3] * 1.0001f + 1.0e-6f)
            {
                why = name + " has a sphere its parent's does not hold";
                return false;
            }
        }
    }
    for (const std::uint32_t index : data.proxyIndices)
    {
        if (index >= data.proxyVertices.size())
        {
            why = "the coarse form names a vertex it does not have";
            return false;
        }
    }
    for (const SubMesh& subMesh : data.proxySubMeshes)
    {
        if (static_cast<std::uint64_t>(subMesh.indexOffset) + subMesh.indexCount > data.proxyIndices.size() ||
            std::find(data.materials.begin(), data.materials.end(), subMesh.material) == data.materials.end())
        {
            why = "the coarse form has a range past its indices, or of a material the mesh does not have";
            return false;
        }
    }
    return true;
}

} // namespace mh
