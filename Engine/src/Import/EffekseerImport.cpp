#include "MostlyHarmless/EffekseerImport.h"

#include "MostlyHarmless/AnimCurve.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Scene.h"

#include <stb_image.h>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <functional>
#include <iterator>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <unordered_map>

namespace mh
{

namespace
{

// Effekseer's time is frames of a sixtieth of a second.
constexpr float kFps = 60.f;

// The effect as its editor saves it: elements with a name and either a text or children.
// No attributes: Effekseer writes none.
struct Xml
{
    std::string name;
    std::string text;
    std::vector<Xml> children;

    const Xml* child(const char* wanted) const
    {
        for (const Xml& one : children)
        {
            if (one.name == wanted)
            {
                return &one;
            }
        }
        return nullptr;
    }
    // "A/B/C" from here.
    const Xml* at(const char* path) const
    {
        const Xml* here = this;
        std::string part;
        for (const char* c = path;; ++c)
        {
            if (*c == '/' || *c == '\0')
            {
                here = here->child(part.c_str());
                if (!here || *c == '\0')
                {
                    return here;
                }
                part.clear();
            }
            else
            {
                part.push_back(*c);
            }
        }
    }
};

std::string unescaped(const std::string& text)
{
    if (text.find('&') == std::string::npos)
    {
        return text;
    }
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '&')
        {
            const std::size_t end = text.find(';', i);
            const std::string name = end == std::string::npos ? std::string() : text.substr(i + 1, end - i - 1);
            const char* as = name == "amp" ? "&" : name == "lt" ? "<" : name == "gt" ? ">" : name == "quot" ? "\"" : name == "apos" ? "'" : nullptr;
            if (as)
            {
                out += as;
                i = end;
                continue;
            }
        }
        out.push_back(text[i]);
    }
    return out;
}

std::string trimmed(const std::string& text)
{
    std::size_t first = 0;
    std::size_t last = text.size();
    while (first < last && std::isspace(static_cast<unsigned char>(text[first])))
    {
        ++first;
    }
    while (last > first && std::isspace(static_cast<unsigned char>(text[last - 1])))
    {
        --last;
    }
    return text.substr(first, last - first);
}

// The text form (.efkproj). False when it is not well formed.
bool parseXmlText(const std::string& text, Xml& top)
{
    std::vector<Xml*> open;
    top = Xml{};
    open.push_back(&top);
    std::size_t at = 0;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF)
    {
        at = 3; // the byte order mark
    }
    while (at < text.size())
    {
        const std::size_t tag = text.find('<', at);
        if (tag == std::string::npos)
        {
            break;
        }
        if (tag > at && open.size() > 1)
        {
            open.back()->text += text.substr(at, tag - at);
        }
        if (text.compare(tag, 4, "<!--") == 0)
        {
            const std::size_t end = text.find("-->", tag);
            if (end == std::string::npos)
            {
                return false;
            }
            at = end + 3;
            continue;
        }
        const std::size_t close = text.find('>', tag);
        if (close == std::string::npos)
        {
            return false;
        }
        at = close + 1;
        if (text[tag + 1] == '?' || text[tag + 1] == '!')
        {
            continue;
        }
        if (text[tag + 1] == '/')
        {
            if (open.size() < 2)
            {
                return false;
            }
            Xml* done = open.back();
            done->text = done->children.empty() ? unescaped(trimmed(done->text)) : std::string();
            open.pop_back();
            continue;
        }
        const bool empty = text[close - 1] == '/';
        std::string name = text.substr(tag + 1, close - tag - 1 - (empty ? 1 : 0));
        const std::size_t space = name.find_first_of(" \t\r\n");
        if (space != std::string::npos)
        {
            name.resize(space);
        }
        if (name.empty())
        {
            return false;
        }
        open.back()->children.emplace_back();
        Xml* made = &open.back()->children.back();
        made->name = name;
        if (!empty)
        {
            open.push_back(made);
        }
    }
    return open.size() == 1;
}

// Reads little-endian numbers out of a block, and stops being good past its end.
struct Bytes
{
    const std::uint8_t* data = nullptr;
    std::size_t size = 0;
    std::size_t at = 0;
    bool good = true;

    bool have(std::size_t count)
    {
        good = good && count <= size - std::min(at, size) && at <= size;
        return good;
    }
    std::int16_t i16()
    {
        if (!have(2))
        {
            return 0;
        }
        const std::uint16_t value = static_cast<std::uint16_t>(data[at] | (data[at + 1] << 8));
        at += 2;
        return static_cast<std::int16_t>(value);
    }
    std::uint32_t u32()
    {
        if (!have(4))
        {
            return 0;
        }
        const std::uint32_t value = static_cast<std::uint32_t>(data[at]) | (static_cast<std::uint32_t>(data[at + 1]) << 8) |
                                    (static_cast<std::uint32_t>(data[at + 2]) << 16) |
                                    (static_cast<std::uint32_t>(data[at + 3]) << 24);
        at += 4;
        return value;
    }
    std::string text()
    {
        const std::uint16_t length = static_cast<std::uint16_t>(i16());
        if (!have(length))
        {
            return {};
        }
        std::string out(reinterpret_cast<const char*>(data + at), length);
        at += length;
        return out;
    }
};

// The compact form inside a .efkefc: a table of names, a table of texts, then the tree.
bool readPackedElements(
    Bytes& in,
    const std::unordered_map<int, std::string>& names,
    const std::unordered_map<int, std::string>& texts,
    Xml& into,
    int depth)
{
    if (depth > 64)
    {
        return false;
    }
    const int count = in.i16();
    for (int i = 0; i < count && in.good; ++i)
    {
        const int nameKey = in.i16();
        const auto name = names.find(nameKey);
        if (name == names.end())
        {
            return false;
        }
        into.children.emplace_back();
        into.children.back().name = name->second;
        if (static_cast<std::int32_t>(in.u32()) > 0)
        {
            const auto text = texts.find(in.i16());
            if (text != texts.end())
            {
                into.children.back().text = text->second;
            }
        }
        if (static_cast<std::int32_t>(in.u32()) > 0)
        {
            // The vector may grow below: take the element again afterwards, not a reference.
            Xml inner;
            inner.name = into.children.back().name;
            inner.text = into.children.back().text;
            if (!readPackedElements(in, names, texts, inner, depth + 1))
            {
                return false;
            }
            into.children.back() = std::move(inner);
        }
    }
    return in.good;
}

bool parseEfkefc(const std::vector<std::uint8_t>& file, Xml& top)
{
    Bytes in{file.data(), file.size(), 8, true};
    while (in.at + 8 <= file.size())
    {
        const std::string fourcc(reinterpret_cast<const char*>(file.data() + in.at), 4);
        in.at += 4;
        const std::uint32_t size = in.u32();
        if (!in.have(size))
        {
            return false;
        }
        if (fourcc != "EDIT")
        {
            in.at += size;
            continue;
        }
        int length = 0;
        char* plain = stbi_zlib_decode_malloc(reinterpret_cast<const char*>(file.data() + in.at), static_cast<int>(size), &length);
        if (!plain || length <= 0)
        {
            std::free(plain);
            return false;
        }
        Bytes packed{reinterpret_cast<const std::uint8_t*>(plain), static_cast<std::size_t>(length), 0, true};
        std::unordered_map<int, std::string> names;
        std::unordered_map<int, std::string> texts;
        for (std::unordered_map<int, std::string>* table : {&names, &texts})
        {
            const int count = packed.i16();
            for (int i = 0; i < count && packed.good; ++i)
            {
                std::string text = packed.text();
                const int key = packed.i16();
                (*table)[key] = std::move(text);
            }
        }
        top = Xml{};
        const bool read = packed.good && readPackedElements(packed, names, texts, top, 0);
        std::free(plain);
        return read;
    }
    return false;
}

float numberOf(const Xml* element, float fallback)
{
    if (!element || element->text.empty())
    {
        return fallback;
    }
    char* end = nullptr;
    const float value = std::strtof(element->text.c_str(), &end);
    return end == element->text.c_str() ? fallback : value;
}

float number(const Xml* from, const char* path, float fallback)
{
    return from ? numberOf(from->at(path), fallback) : fallback;
}

int whole(const Xml* from, const char* path, int fallback)
{
    return static_cast<int>(std::lround(number(from, path, static_cast<float>(fallback))));
}

bool flag(const Xml* from, const char* path, bool fallback)
{
    const Xml* element = from ? from->at(path) : nullptr;
    if (!element || element->text.empty())
    {
        return fallback;
    }
    return element->text[0] == 'T' || element->text[0] == 't' || element->text[0] == '1';
}

// A value with its random range. What the file leaves out is the default.
struct Range
{
    float min = 0.f;
    float max = 0.f;
    float mean() const { return (min + max) * 0.5f; }
    float half() const { return (max - min) * 0.5f; }
    bool random() const { return max - min > 1.0e-6f; }
};

Range rangeOf(const Xml* element, float fallback)
{
    Range range{fallback, fallback};
    if (!element)
    {
        return range;
    }
    if (element->children.empty())
    {
        // An old file: the number alone.
        range.min = range.max = numberOf(element, fallback);
        return range;
    }
    range.max = numberOf(element->child("Max"), fallback);
    range.min = numberOf(element->child("Min"), fallback);
    if (range.min > range.max)
    {
        std::swap(range.min, range.max);
    }
    return range;
}

Range range(const Xml* from, const char* path, float fallback)
{
    return rangeOf(from ? from->at(path) : nullptr, fallback);
}

struct Range3
{
    Range x, y, z;
    vector3 mean() const { return {x.mean(), y.mean(), z.mean()}; }
    vector3 half() const { return {x.half(), y.half(), z.half()}; }
    vector3 low() const { return {x.min, y.min, z.min}; }
    vector3 high() const { return {x.max, y.max, z.max}; }
    bool random() const { return x.random() || y.random() || z.random(); }
};

Range3 range3(const Xml* from, const char* path, float fallback)
{
    const Xml* element = from ? from->at(path) : nullptr;
    Range3 out;
    out.x = rangeOf(element ? element->child("X") : nullptr, fallback);
    out.y = rangeOf(element ? element->child("Y") : nullptr, fallback);
    out.z = rangeOf(element ? element->child("Z") : nullptr, fallback);
    return out;
}

vector3 vec3Of(const Xml* from, const char* path, float fallback)
{
    const Xml* element = from ? from->at(path) : nullptr;
    return {
        numberOf(element ? element->child("X") : nullptr, fallback),
        numberOf(element ? element->child("Y") : nullptr, fallback),
        numberOf(element ? element->child("Z") : nullptr, fallback)};
}

// A colour, 0 to 1, each channel with its range.
struct Rgba
{
    Range r, g, b, a;
    vector3 low() const { return {r.min, g.min, b.min}; }
    vector3 high() const { return {r.max, g.max, b.max}; }
    vector3 mean() const { return {r.mean(), g.mean(), b.mean()}; }
    bool random() const { return r.random() || g.random() || b.random(); }
};

Rgba rgbaOf(const Xml* element, float fallbackAlpha = 255.f)
{
    Rgba out;
    const auto channel = [&](const char* name, float fallback) {
        Range value = rangeOf(element ? element->child(name) : nullptr, fallback);
        value.min = std::max(0.f, std::min(1.f, value.min / 255.f));
        value.max = std::max(0.f, std::min(1.f, value.max / 255.f));
        return value;
    };
    out.r = channel("R", 255.f);
    out.g = channel("G", 255.f);
    out.b = channel("B", 255.f);
    out.a = channel("A", fallbackAlpha);
    return out;
}

// One channel of an F-curve: its keys as (frame, value).
struct CurveKeys
{
    std::vector<std::pair<float, float>> keys;
    float sample(float frame) const
    {
        if (keys.empty())
        {
            return 0.f;
        }
        if (frame <= keys.front().first)
        {
            return keys.front().second;
        }
        for (std::size_t i = 1; i < keys.size(); ++i)
        {
            if (frame <= keys[i].first)
            {
                const float span = keys[i].first - keys[i - 1].first;
                const float u = span > 0.f ? (frame - keys[i - 1].first) / span : 0.f;
                return keys[i - 1].second + (keys[i].second - keys[i - 1].second) * u;
            }
        }
        return keys.back().second;
    }
};

CurveKeys curveKeys(const Xml* channel)
{
    CurveKeys out;
    if (!channel)
    {
        return out;
    }
    for (const Xml& key : channel->children)
    {
        if (key.name.compare(0, 3, "Key") == 0)
        {
            out.keys.emplace_back(numberOf(key.child("Frame"), 0.f), numberOf(key.child("Value"), 0.f));
        }
    }
    std::sort(out.keys.begin(), out.keys.end());
    return out;
}

CurveInterp easingOf(const Xml* easing)
{
    switch (whole(easing, "Type", 0))
    {
    case 1:
        return CurveInterp::Linear;
    case 10:
        return CurveInterp::EaseInQuad;
    case 11:
        return CurveInterp::EaseOutQuad;
    case 12:
        return CurveInterp::EaseInOutQuad;
    case 20:
        return CurveInterp::EaseInCubic;
    case 21:
        return CurveInterp::EaseOutCubic;
    case 22:
        return CurveInterp::EaseInOutCubic;
    case 30:
        return CurveInterp::EaseInQuart;
    case 31:
        return CurveInterp::EaseOutQuart;
    case 32:
        return CurveInterp::EaseInOutQuart;
    case 40:
        return CurveInterp::EaseInQuint;
    case 41:
        return CurveInterp::EaseOutQuint;
    case 42:
        return CurveInterp::EaseInOutQuint;
    case 50:
        return CurveInterp::EaseInBack;
    case 51:
        return CurveInterp::EaseOutBack;
    case 52:
        return CurveInterp::EaseInOutBack;
    case 60:
        return CurveInterp::EaseInBounce;
    case 61:
        return CurveInterp::EaseOutBounce;
    case 62:
        return CurveInterp::EaseInOutBounce;
    default:
        break;
    }
    // The old kind: how fast it starts and ends. Slow at an end is an ease there.
    const int start = whole(easing, "StartSpeed", 0);
    const int end = whole(easing, "EndSpeed", 0);
    if (start < 0 && end < 0)
    {
        return CurveInterp::EaseInOutQuad;
    }
    if (start < 0 || end > 0)
    {
        return CurveInterp::EaseInQuad;
    }
    if (end < 0 || start > 0)
    {
        return CurveInterp::EaseOutQuad;
    }
    return CurveInterp::Linear;
}

ParticleEmitter::Inherit inheritOf(int bind)
{
    // NotBind, WhenCreating, Already (always), NotBind_Root, and the two that follow.
    switch (bind)
    {
    case 1:
    case 5:
        return ParticleEmitter::Inherit::Birth;
    case 2:
        return ParticleEmitter::Inherit::Always;
    default:
        return ParticleEmitter::Inherit::Never;
    }
}

struct Importer
{
    Scene& scene;
    const EffekseerImportOptions& options;
    std::filesystem::path folder;
    EffekseerImportResult& result;
    std::set<std::string> names;
    std::map<std::string, std::string> textures;
    // Width and height in pixels of each texture found, by the name the effect gives it.
    std::map<std::string, std::pair<int, int>> pixels;
    // The mesh id of each model found, by the name the effect gives it.
    std::map<std::string, std::string> meshes;
    // The effect's levels of detail: the distance each one after the first starts at, in
    // metres; none when the effect has none.
    std::vector<float> lodDistances;
    // An F-curve that does not say counts its time in percent of the life (the editor
    // leaves out what is the default, and percent is the default since 1.6).
    bool percentCurves = false;

    std::string white;
    bool whiteMade = false;
    std::string whiteTexture()
    {
        if (whiteMade || !options.texture)
        {
            return white;
        }
        whiteMade = true;
        std::error_code ec;
        const std::filesystem::path file = std::filesystem::temp_directory_path(ec) / "mh-effekseer" / "efk_white.png";
        std::filesystem::create_directories(file.parent_path(), ec);
        Image image;
        image.width = 4;
        image.height = 4;
        image.pixels.assign(4 * 4 * 4, 255);
        if (saveImage(file, image))
        {
            white = options.texture(file);
        }
        return white;
    }

    std::string meshFor(const std::string& node, const std::string& named)
    {
        if (named.empty())
        {
            note(node, "model not imported: the node names none");
            return {};
        }
        const auto known = meshes.find(named);
        if (known != meshes.end())
        {
            return known->second;
        }
        std::string id;
        std::string file = named;
        std::replace(file.begin(), file.end(), '\\', '/');
        const std::filesystem::path path = (folder / pathFromUtf8(file)).lexically_normal();
        std::ifstream in(path, std::ios::binary);
        const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        Mesh mesh;
        int frames = 1;
        if (bytes.empty())
        {
            note(node, "model not found: " + file);
        }
        else if (!readEffekseerModel(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size(), mesh, &frames))
        {
            note(node, "model not read: " + file);
        }
        else if (!options.mesh)
        {
            note(node, "model not imported: nowhere to put it (" + file + ")");
        }
        else
        {
            id = options.mesh(mesh, pathToUtf8(path.stem()));
            if (id.empty())
            {
                note(node, "model not imported: " + file);
            }
            else if (frames > 1)
            {
                note(node, "animated model imported as its first frame");
            }
        }
        meshes[named] = id;
        return id;
    }

    void note(const std::string& node, const std::string& what)
    {
        const std::string line = node + ": " + what;
        if (std::find(result.notes.begin(), result.notes.end(), line) == result.notes.end())
        {
            result.notes.push_back(line);
        }
    }

    std::string uniqueName(std::string wanted)
    {
        if (wanted.empty())
        {
            wanted = "Node";
        }
        std::string name = wanted;
        for (int n = 2; names.count(name) != 0; ++n)
        {
            name = wanted + " " + std::to_string(n);
        }
        names.insert(name);
        return name;
    }

    std::string textureFor(const std::string& node, const std::string& named)
    {
        if (named.empty())
        {
            return {};
        }
        const auto known = textures.find(named);
        if (known != textures.end())
        {
            return known->second;
        }
        std::string file = named;
        std::replace(file.begin(), file.end(), '\\', '/');
        if (options.texture)
        {
            const std::filesystem::path image = (folder / pathFromUtf8(file)).lexically_normal();
            std::error_code ec;
            if (!std::filesystem::is_regular_file(image, ec))
            {
                note(node, "texture not found: " + file);
                file.clear();
            }
            else
            {
                std::ifstream in(image, std::ios::binary);
                const std::vector<char> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                int width = 0;
                int height = 0;
                int channels = 0;
                if (!bytes.empty() &&
                    stbi_info_from_memory(reinterpret_cast<const stbi_uc*>(bytes.data()), static_cast<int>(bytes.size()), &width, &height, &channels))
                {
                    pixels[named] = {width, height};
                }
                file = options.texture(image);
                if (file.empty())
                {
                    note(node, "texture not imported: " + named);
                }
            }
        }
        textures[named] = file;
        return file;
    }

    // A colour setting: "<prefix>" says which kind, "<prefix>_Fixed" and the others hold it.
    void applyColor(const std::string& node, const Xml* drawing, const std::string& prefix, ParticleEmitter& emitter, float lifeFrames)
    {
        // Since 1.7 the colour of a sprite and of a model is one block of its own.
        const Xml* block = drawing ? drawing->child("ColorAll") : nullptr;
        if (block && block->children.empty())
        {
            block = nullptr;
        }
        const auto part = [&](const char* which) -> const Xml* {
            if (block)
            {
                return block->child(which);
            }
            return drawing ? drawing->at((prefix + "_" + which).c_str()) : nullptr;
        };
        const int kind = block ? whole(block, "Type", 0) : whole(drawing, prefix.c_str(), 0);
        emitter.setColor({1.f, 1.f, 1.f});
        emitter.setAlphaStart(1.f);
        if (kind == 0)
        {
            const Rgba fixed = rgbaOf(part("Fixed"));
            emitter.setColor(fixed.mean());
            emitter.setAlphaStart(fixed.a.mean());
        }
        else if (kind == 1)
        {
            const Rgba random = rgbaOf(part("Random"));
            emitter.setColor(random.low());
            emitter.setColorMax(random.high());
            emitter.setColorRandom(random.random());
            emitter.setAlphaStart(random.a.min);
            if (random.a.random())
            {
                emitter.setAlphaMax(random.a.max);
                emitter.setAlphaRandom(true);
            }
        }
        else if (kind == 2)
        {
            const Xml* easing = part("Easing");
            const Rgba start = rgbaOf(easing ? easing->child("Start") : nullptr);
            const Rgba end = rgbaOf(easing ? easing->child("End") : nullptr);
            ColorOverLifetimeModule module;
            module.enabled = true;
            module.gradient.keys = {{0.f, start.mean(), start.a.mean()}, {1.f, end.mean(), end.a.mean()}};
            if (start.random() || end.random() || start.a.random() || end.a.random())
            {
                // Each particle between the least and the most of both ends.
                module.gradient.keys = {{0.f, start.low(), start.a.min}, {1.f, end.low(), end.a.min}};
                module.gradientMax.keys = {{0.f, start.high(), start.a.max}, {1.f, end.high(), end.a.max}};
                module.random = true;
            }
            emitter.setColorOverLifetime(module);
        }
        else if (kind == 3)
        {
            const Xml* curve = part("FCurve");
            const Xml* keys = curve ? curve->at("FCurve/Keys") : nullptr;
            const CurveKeys r = curveKeys(keys ? keys->child("R") : nullptr);
            const CurveKeys g = curveKeys(keys ? keys->child("G") : nullptr);
            const CurveKeys b = curveKeys(keys ? keys->child("B") : nullptr);
            const CurveKeys a = curveKeys(keys ? keys->child("A") : nullptr);
            // In frames unless the curve says percent of the life.
            const bool percent = whole(keys, "Timeline", 0) == 1;
            const float span = percent ? 100.f : std::max(1.f, lifeFrames);
            const auto channel = [&](const CurveKeys& one, float frame) {
                return one.keys.empty() ? 1.f : std::max(0.f, std::min(1.f, one.sample(frame) / 255.f));
            };
            ColorOverLifetimeModule module;
            module.enabled = true;
            for (int i = 0; i <= 8; ++i)
            {
                const float t = static_cast<float>(i) / 8.f;
                const float frame = t * span;
                module.gradient.keys.push_back({t, {channel(r, frame), channel(g, frame), channel(b, frame)}, channel(a, frame)});
            }
            emitter.setColorOverLifetime(module);
        }
        else if (kind == 4)
        {
            // Colour marks and alpha marks, each with its place from 0 to 1 along the life,
            // into one list of keys: a key wherever either has a mark.
            const Xml* gradient = part("Gradient");
            std::vector<std::pair<float, vector3>> colours;
            std::vector<std::pair<float, float>> alphas;
            if (const Xml* marks = gradient ? gradient->child("ColorMarkers") : nullptr)
            {
                for (const Xml& key : marks->children)
                {
                    const float strength = number(&key, "Intensity", 1.f);
                    colours.emplace_back(
                        std::max(0.f, std::min(1.f, number(&key, "Position", 0.f))),
                        vector3{number(&key, "ColorR", 1.f), number(&key, "ColorG", 1.f), number(&key, "ColorB", 1.f)} * strength);
                }
            }
            if (const Xml* marks = gradient ? gradient->child("AlphaMarkers") : nullptr)
            {
                for (const Xml& key : marks->children)
                {
                    alphas.emplace_back(
                        std::max(0.f, std::min(1.f, number(&key, "Position", 0.f))),
                        std::max(0.f, std::min(1.f, number(&key, "Alpha", 1.f))));
                }
            }
            const auto byPlace = [](const auto& a, const auto& b) { return a.first < b.first; };
            std::stable_sort(colours.begin(), colours.end(), byPlace);
            std::stable_sort(alphas.begin(), alphas.end(), byPlace);
            const auto colourAt = [&](float t) {
                if (colours.empty())
                {
                    return vector3{1.f, 1.f, 1.f};
                }
                if (t <= colours.front().first)
                {
                    return colours.front().second;
                }
                for (std::size_t i = 1; i < colours.size(); ++i)
                {
                    if (t <= colours[i].first)
                    {
                        const float span = colours[i].first - colours[i - 1].first;
                        const float u = span > 0.f ? (t - colours[i - 1].first) / span : 0.f;
                        return colours[i - 1].second + (colours[i].second - colours[i - 1].second) * u;
                    }
                }
                return colours.back().second;
            };
            const auto alphaAt = [&](float t) {
                if (alphas.empty())
                {
                    return 1.f;
                }
                if (t <= alphas.front().first)
                {
                    return alphas.front().second;
                }
                for (std::size_t i = 1; i < alphas.size(); ++i)
                {
                    if (t <= alphas[i].first)
                    {
                        const float span = alphas[i].first - alphas[i - 1].first;
                        const float u = span > 0.f ? (t - alphas[i - 1].first) / span : 0.f;
                        return alphas[i - 1].second + (alphas[i].second - alphas[i - 1].second) * u;
                    }
                }
                return alphas.back().second;
            };
            std::vector<float> places;
            for (const auto& mark : colours)
            {
                places.push_back(mark.first);
            }
            for (const auto& mark : alphas)
            {
                places.push_back(mark.first);
            }
            std::sort(places.begin(), places.end());
            places.erase(
                std::unique(places.begin(), places.end(), [](float a, float b) { return std::fabs(a - b) < 1.0e-4f; }),
                places.end());
            if (!places.empty())
            {
                ColorOverLifetimeModule module;
                module.enabled = true;
                for (const float t : places)
                {
                    module.gradient.keys.push_back({t, colourAt(t), alphaAt(t)});
                }
                emitter.setColorOverLifetime(module);
            }
        }
        else
        {
            note(node, "this kind of colour not imported");
        }
    }

    void build(const Xml& from, Node* above, bool fed, float parentLive, float parentScale)
    {
        const std::string name = uniqueName(from.child("Name") ? from.child("Name")->text : std::string("Node"));
        Node* node = scene.createParticleNode(above, name);
        ParticleEmitter* found = nullptr;
        if (node)
        {
            for (const auto& object : node->objects())
            {
                found = object && object->asParticleEmitter() ? object->asParticleEmitter() : found;
            }
        }
        if (!found)
        {
            return;
        }
        ParticleEmitter& emitter = *found;
        ++result.emitters;

        const Xml* common = from.child("CommonValues");
        const Xml* drawing = from.child("DrawingValues");
        const Xml* render = from.child("RendererCommonValues");

        // Ours from scratch: nothing of a new emitter's fountain.
        emitter.setSpread(0.f);
        emitter.setVelocity({0.f, 0.f, 0.f});
        emitter.setSpeedMin(0.f);
        emitter.setSpeedMax(0.f);
        emitter.setGravityEnabled(false);
        emitter.setEmissionShape(EmissionShape::Point);

        // Under another node: fed by its particles.
        const int bindPosition = whole(common, "LocationEffectType", 2);
        const int bindRotation = whole(common, "RotationEffectType", 2);
        const int bindScale = whole(common, "ScaleEffectType", 2);
        float unit = options.scale;
        if (fed)
        {
            ParticleEmitter::ParentParticles link;
            link.enabled = true;
            link.position = inheritOf(bindPosition);
            link.rotation = inheritOf(bindRotation);
            link.scale = inheritOf(bindScale);
            link.color = inheritOf(whole(render, "ColorInheritType", 0));
            link.dieWithParent = flag(common, "Removal/WhenParentIsRemoved", flag(common, "RemoveWhenParentIsRemoved", false));
            emitter.setParentParticles(link);
            if (bindPosition == 4 || bindPosition == 5)
            {
                note(name, "following the parent with a delay not imported");
            }
            if (link.scale != ParticleEmitter::Inherit::Never)
            {
                // Ours inherits how much the parent has grown; its size at birth goes in here.
                unit *= parentScale;
            }
        }

        // Life.
        Range life = range(common, "Life", 100.f);
        life.min = std::max(1.f, life.min);
        life.max = std::max(1.f, life.max);
        const bool mortal = flag(common, "Removal/WhenLifeIsExtinct", flag(common, "RemoveWhenLifeIsExtinct", true));
        if (!mortal)
        {
            // Not removed when its life ends; the life still times what changes over it.
            emitter.setImmortal(true);
        }
        emitter.setLifetimeMin(life.min / kFps);
        emitter.setLifetimeMax(life.max / kFps);
        const float lifeFrames = life.mean();


        // Levels of detail. Effekseer picks one level for the effect by its distance to the
        // camera, and each node says in which levels it is itself; out of them it is hidden,
        // or stops being born, or both. Ours are per emitter: a level for each of the
        // effect's, saying what this node does in it.
        if (!lodDistances.empty())
        {
            const int matching = whole(common, "LodParameter/MatchingLODs", 15);
            const int behaviour = whole(common, "LodParameter/LodBehaviour", 0);
            ParticleEmitter::LodSettings lod;
            bool differs = false;
            for (std::size_t level = 0; level <= lodDistances.size(); ++level)
            {
                const bool whole1 = (matching & (1 << level)) != 0;
                if (level == 0 && whole1)
                {
                    // Nearer than the first level an emitter of ours is whole anyway.
                    continue;
                }
                ParticleEmitter::LodLevel entry;
                entry.distance = level == 0 ? 0.f : lodDistances[level - 1];
                entry.rateScale = 1.f;
                if (!whole1)
                {
                    differs = true;
                    // 0 hidden but still born; 1 drawn but no more born; 2 neither.
                    entry.hidden = behaviour != 1;
                    entry.emitWhileHidden = behaviour == 0;
                    entry.rateScale = behaviour == 0 ? 1.f : 0.f;
                }
                lod.levels.push_back(entry);
            }
            if (differs)
            {
                lod.enabled = true;
                emitter.setLod(lod);
            }
        }

        // How many are born and when. Each one after the first comes an interval later.
        const Xml* generation = common ? common->child("Generation") : nullptr;
        const Xml* most = common ? common->child("MaxGeneration") : nullptr;
        const bool endless = most && flag(most, "Infinite", false);
        const int count = std::max(1, most && most->children.empty() ? static_cast<int>(numberOf(most, 1.f))
                                                                       : whole(most, "Value", 1));
        const Range interval = generation && generation->child("GenerationTime")
                                   ? range(generation, "GenerationTime", 1.f)
                                   : range(common, "GenerationTime", 1.f);
        const Range offset = generation && generation->child("GenerationTimeOffset")
                                 ? range(generation, "GenerationTimeOffset", 0.f)
                                 : range(common, "GenerationTimeOffset", 0.f);
        const float every = std::max(1.0e-4f, interval.mean());
        if (whole(generation, "Timing", 0) == 1)
        {
            note(name, "born by a trigger: imported as born at the start");
        }
        emitter.setStartDelay(std::max(0.f, offset.mean()) / kFps);
        ParticleEmitter::Burst first;
        first.time = 0.f;
        first.countMin = first.countMax = 1;
        float alive = 1.f;
        if (endless)
        {
            emitter.setPlayMode(ParticlePlayMode::Loop);
            emitter.setDuration(0.f);
            emitter.setRate(kFps / every);
            emitter.setBursts({first});
            alive = life.max / every + 2.f;
        }
        else
        {
            emitter.setPlayMode(ParticlePlayMode::Once);
            if (count > 1 && static_cast<float>(count) * every <= 6.f)
            {
                // All of them within a tenth of a second, which is one step of ours: one burst.
                first.countMin = first.countMax = count;
                emitter.setRate(0.f);
                emitter.setDuration(0.01f);
            }
            else if (count > 1)
            {
                emitter.setRate(kFps / every);
                emitter.setDuration((static_cast<float>(count) - 0.5f) * every / kFps);
            }
            else
            {
                emitter.setRate(0.f);
                emitter.setDuration(0.01f);
            }
            emitter.setBursts({first});
            alive = std::min(static_cast<float>(count), life.max / every + 2.f);
        }
        if (!mortal)
        {
            // None goes: every one born is still there.
            alive = endless ? static_cast<float>(ParticleEmitter::kMaxParticles) : static_cast<float>(count);
        }
        const float live = alive * std::max(1.f, parentLive);
        if (live > static_cast<float>(ParticleEmitter::kMaxParticles))
        {
            note(name, "more particles alive than an emitter holds (" + std::to_string(ParticleEmitter::kMaxParticles) + ")");
        }
        emitter.setMaxParticles(static_cast<int>(std::max(16.f, std::min(static_cast<float>(ParticleEmitter::kMaxParticles), std::ceil(live * 1.25f) + 4.f))));

        // Where they are born and how they move.
        const Xml* location = from.child("LocationValues");
        vector3 place{};
        vector3 box{};
        vector3 velocityLow{};
        vector3 velocityHigh{};
        std::vector<ParticleEmitter::ForceField> forces;
        const auto accelerate = [&](const vector3& perFrame, bool world) {
            const float length = perFrame.length();
            if (length <= 1.0e-9f)
            {
                return;
            }
            ParticleEmitter::ForceField field;
            field.type = ParticleForceType::Directional;
            field.strength = length * kFps * kFps * unit;
            field.axis = perFrame * (1.f / length);
            field.worldSpace = world;
            forces.push_back(field);
        };
        // What follows turns Effekseer's eased values and F-curves into our curves, for
        // the place and for the turn.
        const auto axisEase = [&](const Xml* easing, const char* axisKey) {
            if (!flag(easing, "IsIndividualTypeEnabled", false))
            {
                return easingOf(easing);
            }
            Xml one;
            Xml type;
            type.name = "Type";
            type.text = std::to_string(whole(easing, axisKey, 1));
            one.children.push_back(type);
            return easingOf(&one);
        };
        const auto easedCurve = [&](const Range& start, const Range& end, CurveInterp interp, float by, FloatCurve& out) {
            AnimCurve::Key head{0.f, start.min * by, interp};
            AnimCurve::Key tail{1.f, end.min * by};
            out.curve.keys = {head, tail};
            out.mode = CurveMode::Curve;
            if (start.random() || end.random())
            {
                AnimCurve::Key headMax{0.f, start.max * by, interp};
                AnimCurve::Key tailMax{1.f, end.max * by};
                out.curveMax.keys = {headMax, tailMax};
                out.mode = CurveMode::RandomCurves;
            }
        };
        const auto channelCurve = [&](const Xml* keys, const char* axis, float by, FloatCurve& out) {
            const Xml* channel = keys ? keys->child(axis) : nullptr;
            if (!channel)
            {
                return false;
            }
            const bool percent = keys->child("Timeline") ? whole(keys, "Timeline", 1) == 1 : percentCurves;
            const float span = percent ? 100.f : std::max(1.f, lifeFrames);
            AnimCurve curve;
            for (const Xml& key : channel->children)
            {
                if (key.name.compare(0, 3, "Key") != 0)
                {
                    continue;
                }
                const float frame = number(&key, "Frame", 0.f);
                const float value = number(&key, "Value", 0.f);
                AnimCurve::Key made;
                made.t = std::max(0.f, std::min(1.f, frame / span));
                made.v = value * by;
                if (whole(&key, "InterpolationType", 0) == 0)
                {
                    // A Bezier key: the slope its two handles give.
                    const float leftX = number(&key, "LeftX", frame);
                    const float leftY = number(&key, "LeftY", value);
                    const float rightX = number(&key, "RightX", frame);
                    const float rightY = number(&key, "RightY", value);
                    made.interp = CurveInterp::Smooth;
                    made.autoTangent = false;
                    made.inTangent = std::fabs(frame - leftX) > 1.0e-4f ? (value - leftY) / (frame - leftX) * span * by : 0.f;
                    made.outTangent = std::fabs(rightX - frame) > 1.0e-4f ? (rightY - value) / (rightX - frame) * span * by : 0.f;
                }
                curve.keys.push_back(made);
            }
            if (curve.keys.empty())
            {
                return false;
            }
            curve.sortKeys();
            const float low = number(channel, "OffsetMin", 0.f) * by;
            const float high = number(channel, "OffsetMax", 0.f) * by;
            out.mode = CurveMode::Curve;
            out.curve = curve;
            if (std::fabs(low) > 1.0e-6f || std::fabs(high) > 1.0e-6f)
            {
                out.mode = CurveMode::RandomCurves;
                out.curveMax = curve;
                for (AnimCurve::Key& key : out.curve.keys)
                {
                    key.v += low;
                }
                for (AnimCurve::Key& key : out.curveMax.keys)
                {
                    key.v += high;
                }
            }
            if (whole(channel, "StartType", 0) != 0 || whole(channel, "EndType", 0) != 0)
            {
                note(name, "curve that repeats imported once through");
            }
            return true;
        };
        switch (whole(location, "Type", 0))
        {
        case 0:
            place = vec3Of(location, "Fixed/Location", 0.f);
            break;
        case 1:
        {
            const Range3 at = range3(location, "PVA/Location", 0.f);
            const Range3 velocity = range3(location, "PVA/Velocity", 0.f);
            const Range3 acceleration = range3(location, "PVA/Acceleration", 0.f);
            place = at.mean();
            box = at.half();
            velocityLow = velocity.low() * kFps;
            velocityHigh = velocity.high() * kFps;
            // Each particle's own, in the frame it is born in.
            if (acceleration.low().lengthSquared() > 0.f || acceleration.high().lengthSquared() > 0.f)
            {
                emitter.setAccelerationRange(
                    acceleration.low() * (kFps * kFps * unit), acceleration.high() * (kFps * kFps * unit));
            }
            break;
        }
        case 2:
        {
            // From a place to another over the life, by the easing: the whole path is a curve.
            const Xml* easing = location->child("Easing");
            const Range3 start = range3(location, "Easing/Start", 0.f);
            const Range3 end = range3(location, "Easing/End", 0.f);
            ParticleEmitter::PositionOverLifetime path;
            path.enabled = true;
            easedCurve(start.x, end.x, axisEase(easing, "TypeX"), unit, path.x);
            easedCurve(start.y, end.y, axisEase(easing, "TypeY"), unit, path.y);
            easedCurve(start.z, end.z, axisEase(easing, "TypeZ"), unit, path.z);
            emitter.setPositionOverLifetime(path);
            if (flag(easing, "IsMiddleEnabled", false))
            {
                // Through the middle place half way, on a rounded line.
                const Range3 middle = range3(location, "Easing/Middle", 0.f);
                const auto through = [&](FloatCurve& curve, const Range& at) {
                    const auto bend = [&](AnimCurve& line, float value) {
                        if (line.keys.size() != 2)
                        {
                            return;
                        }
                        AnimCurve::Key half{0.5f, value * unit, CurveInterp::Smooth};
                        line.keys[0].interp = CurveInterp::Smooth;
                        line.keys.insert(line.keys.begin() + 1, half);
                    };
                    bend(curve.curve, at.min);
                    if (curve.mode == CurveMode::RandomCurves)
                    {
                        bend(curve.curveMax, at.max);
                    }
                };
                ParticleEmitter::PositionOverLifetime bent = emitter.positionOverLifetime();
                through(bent.x, middle.x);
                through(bent.y, middle.y);
                through(bent.z, middle.z);
                emitter.setPositionOverLifetime(bent);
            }
            break;
        }
        case 3:
        {
            const Xml* keys = location->at("LocationFCurve/FCurve/Keys");
            ParticleEmitter::PositionOverLifetime path;
            const bool x = channelCurve(keys, "X", unit, path.x);
            const bool y = channelCurve(keys, "Y", unit, path.y);
            const bool z = channelCurve(keys, "Z", unit, path.z);
            if (x || y || z)
            {
                path.enabled = true;
                emitter.setPositionOverLifetime(path);
            }
            break;
        }
        case 4:
            note(name, "movement along a NURBS curve not imported");
            break;
        default:
            note(name, "this kind of movement not imported");
            break;
        }

        // A random place of the node's own together with a shape to be born on: the shape is
        // the emitter's, and the random place is added by Position over Lifetime.
        vector3 scatter{};
        const Xml* spawn = from.child("GenerationLocationValues");
        switch (whole(spawn, "Type", 0))
        {
        case 0:
        {
            const Range3 at = range3(spawn, "Point/Location", 0.f);
            place += at.mean();
            box = {box.x + at.half().x, box.y + at.half().y, box.z + at.half().z};
            break;
        }
        case 1:
        {
            const Range radius = range(spawn, "Sphere/Radius", 0.f);
            emitter.setEmissionShape(EmissionShape::Sphere);
            emitter.setSphereRadius(radius.max * unit);
            scatter = box;
            box = {};
            break;
        }
        case 3:
        {
            const Range radius = range(spawn, "Circle/Radius", 0.f);
            const float from0 = range(spawn, "Circle/AngleStart", 0.f).mean();
            const float to = range(spawn, "Circle/AngleEnd", 360.f).mean();
            emitter.setEmissionShape(EmissionShape::Circle);
            emitter.setCircleRadius(radius.max * unit);
            emitter.setRadiusThickness(radius.max > 1.0e-6f ? 1.f - radius.min / radius.max : 0.f);
            emitter.setArcDeg(std::min(360.f, std::fabs(to - from0)));
            scatter = box;
            if (whole(spawn, "Circle/AxisDirection", 2) != 2)
            {
                note(name, "circle on another axis imported on Z");
            }
            if (whole(spawn, "Circle/Type", 0) != 0)
            {
                // In order round the circle, a step a particle; backwards for the reverse.
                const int steps = std::max(1, whole(spawn, "Circle/Division", 8));
                emitter.setArcMode(CircleArcMode::Step);
                emitter.setArcSteps(whole(spawn, "Circle/Type", 0) == 2 ? -steps : steps);
            }
            box = {};
            break;
        }
        case 4:
        {
            const vector3 start = range3(spawn, "Line/PositionStart", 0.f).mean();
            const vector3 end = range3(spawn, "Line/PositionEnd", 0.f).mean();
            const vector3 along = end - start;
            place += (start + end) * 0.5f;
            if (std::fabs(along.y) < 1.0e-5f && std::fabs(along.z) < 1.0e-5f)
            {
                emitter.setEmissionShape(EmissionShape::Line);
                emitter.setLineLength(std::fabs(along.x) * unit);
            }
            else
            {
                box = {std::fabs(along.x) * 0.5f, std::fabs(along.y) * 0.5f, std::fabs(along.z) * 0.5f};
                note(name, "line off the X axis imported as the box round it");
            }
            break;
        }
        default:
            note(name, "born on a model not imported");
            break;
        }
        if (box.lengthSquared() > 0.f)
        {
            emitter.setEmissionShape(EmissionShape::Box);
            emitter.setBoxExtents(box * unit);
        }
        if (scatter.lengthSquared() > 0.f)
        {
            ParticleEmitter::PositionOverLifetime path = emitter.positionOverLifetime();
            const auto spread = [&](FloatCurve& curve, float half) {
                // Only a place that does not move already: a path keeps its own curve.
                if (half > 0.f && curve.mode == CurveMode::Constant)
                {
                    curve.mode = CurveMode::RandomConstants;
                    curve.constant = -half * unit;
                    curve.constantMax = half * unit;
                }
            };
            spread(path.x, scatter.x);
            spread(path.y, scatter.y);
            spread(path.z, scatter.z);
            path.enabled = true;
            emitter.setPositionOverLifetime(path);
        }
        node->setPosition(place * unit);
        if (velocityLow.lengthSquared() > 0.f || velocityHigh.lengthSquared() > 0.f)
        {
            emitter.setVelocityRange(velocityLow * unit, velocityHigh * unit);
        }

        // Forces. Gravity is carried; the others have no sure equal here.
        if (const Xml* fields = from.child("LocationAbsValues"))
        {
            accelerate(vec3Of(fields, "Gravity/Gravity", 0.f), true);
            // The force fields' place and direction are the node's own; a field with a
            // turn has its axis turned (Z first, then X, then Y, as everything here).
            const auto towards = [&](float pull, const Xml* ranges) {
                // To the effect's target, which the game moves; here it is the effect's own
                // place, as in Effekseer's editor until one is set.
                ParticleEmitter::ForceField field;
                field.type = ParticleForceType::Radial;
                field.strength = -pull * kFps * kFps * unit;
                vector3 fromRoot{};
                for (const Node* up = node; up && up != result.root; up = up->parent())
                {
                    fromRoot += up->position();
                }
                field.position = fromRoot * -1.f;
                field.minRadius = std::max(0.f, number(ranges, "MinRange", 0.f)) * unit;
                const float reach = number(ranges, "MaxRange", 0.f) * unit;
                if (reach > field.minRadius)
                {
                    field.falloff = ParticleForceFalloff::Sphere;
                    field.radius = reach;
                    field.power = 0.f;
                }
                forces.push_back(field);
            };
            if (std::fabs(number(fields, "AttractiveForce/Force", 0.f)) > 1.0e-9f)
            {
                towards(number(fields, "AttractiveForce/Force", 0.f), fields->child("AttractiveForce"));
            }
            for (const char* slot : {"LocalForceField1", "LocalForceField2", "LocalForceField3", "LocalForceField4"})
            {
                const Xml* from1 = fields->child(slot);
                const int kind = whole(from1, "Type", 0);
                if (kind == 0)
                {
                    continue;
                }
                if (kind == 8)
                {
                    accelerate(vec3Of(from1, "Gravity/Gravity", 0.f), true);
                    continue;
                }
                const float power = number(from1, "Power", 1.f);
                if (kind == 9)
                {
                    towards(power, from1->child("AttractiveForce"));
                    continue;
                }
                ParticleEmitter::ForceField field;
                field.position = vec3Of(from1, "Position", 0.f) * unit;
                field.axis = quaternion::fromEulerYXZ(vec3Of(from1, "Rotation", 0.f)).rotate({0.f, 1.f, 0.f});
                // Effekseer's power is a change of velocity a frame; ours a second.
                const float perSecond = power * kFps * kFps * unit;
                bool known = true;
                switch (kind)
                {
                case 2:
                    // Away from the field's place.
                    field.type = ParticleForceType::Radial;
                    field.strength = perSecond;
                    break;
                case 3:
                    field.type = ParticleForceType::Directional;
                    field.strength = perSecond;
                    break;
                case 4:
                    // Ours turns by an angle; a constant speed has no equal and is read as one.
                    field.type = ParticleForceType::Vortex;
                    field.strength = power * kFps;
                    note(name, "vortex imported with its strength as degrees a frame: check it by eye");
                    break;
                case 1:
                    field.type = ParticleForceType::Turbulence;
                    field.strength = perSecond;
                    field.frequency = 1.f / std::max(1.0e-3f, number(from1, "Turbulence/FieldScale", 4.f) * unit);
                    field.scrollSpeed = 0.f;
                    note(name, "turbulence imported with a noise of ours: the same strength and scale, another pattern");
                    break;
                case 7:
                    field.type = ParticleForceType::Drag;
                    field.strength = std::max(0.f, power) * kFps;
                    break;
                default:
                    known = false;
                    break;
                }
                if (!known)
                {
                    note(name, "force field not imported (kind " + std::to_string(kind) + ")");
                    continue;
                }
                switch (whole(from1, "Falloff/Type", 0))
                {
                case 1:
                    field.falloff = ParticleForceFalloff::Sphere;
                    break;
                case 2:
                    field.falloff = ParticleForceFalloff::Tube;
                    break;
                case 3:
                    field.falloff = ParticleForceFalloff::Cone;
                    field.coneAngle = number(from1, "Falloff/Cone/MaxAngle", 180.f);
                    break;
                default:
                    break;
                }
                if (field.falloff != ParticleForceFalloff::None)
                {
                    field.radius = number(from1, "Falloff/MaxDistance", 1.f) * unit;
                    field.minRadius = number(from1, "Falloff/MinDistance", 0.f) * unit;
                    field.power = number(from1, "Falloff/Power", 1.f);
                    if (field.falloff == ParticleForceFalloff::Tube)
                    {
                        field.radius = number(from1, "Falloff/Tube/MaxRadius", 1.f) * unit;
                        field.minRadius = number(from1, "Falloff/Tube/MinRadius", 0.f) * unit;
                        field.power = number(from1, "Falloff/Tube/RadiusPower", 1.f);
                    }
                }
                forces.push_back(field);
            }
        }
        if (!forces.empty())
        {
            emitter.setForces(forces);
        }

        // Size: Effekseer's scale of a sprite one unit wide.
        const Xml* scaling = from.child("ScalingValues");
        Range size{1.f, 1.f};
        FloatOverLifetimeModule sizeOver;
        const auto grows = [&](float start, float end, CurveInterp interp) {
            if (std::fabs(end - start) <= 1.0e-6f)
            {
                return;
            }
            sizeOver.enabled = true;
            sizeOver.curve.mode = CurveMode::Curve;
            if (std::fabs(start) > 1.0e-6f)
            {
                AnimCurve::Key head{0.f, 1.f, interp};
                AnimCurve::Key tail{1.f, end / start};
                sizeOver.curve.curve.keys = {head, tail};
            }
            else
            {
                // From nothing: the curve holds the size itself.
                AnimCurve::Key head{0.f, 0.f, interp};
                AnimCurve::Key tail{1.f, 1.f};
                sizeOver.curve.curve.keys = {head, tail};
                size = {end, end};
            }
        };
        const auto moves = [&](const Range& start, float velocity, float acceleration) {
            size = start;
            if (std::fabs(velocity) <= 1.0e-9f && std::fabs(acceleration) <= 1.0e-9f)
            {
                return;
            }
            const float base = std::fabs(start.mean()) > 1.0e-6f ? start.mean() : 1.f;
            if (std::fabs(start.mean()) <= 1.0e-6f)
            {
                size = {1.f, 1.f};
            }
            sizeOver.enabled = true;
            sizeOver.curve.mode = CurveMode::Curve;
            for (int i = 0; i <= 4; ++i)
            {
                const float t = static_cast<float>(i) / 4.f;
                const float frame = t * lifeFrames;
                const float value = start.mean() + velocity * frame + 0.5f * acceleration * frame * frame;
                AnimCurve::Key key{t, std::max(0.f, value / base)};
                sizeOver.curve.curve.keys.push_back(key);
            }
        };
        const auto byCurve = [&](const Xml* keys, const char* channelName) {
            const CurveKeys curve = curveKeys(keys ? keys->child(channelName) : nullptr);
            if (curve.keys.empty())
            {
                return;
            }
            const bool percent = whole(keys, "Timeline", 1) == 1 && curve.keys.back().first <= 100.5f;
            const float span = percent ? 100.f : std::max(1.f, lifeFrames);
            size = {1.f, 1.f};
            sizeOver.enabled = true;
            sizeOver.curve.mode = CurveMode::Curve;
            for (const auto& key : curve.keys)
            {
                AnimCurve::Key made{std::max(0.f, std::min(1.f, key.first / span)), std::max(0.f, key.second)};
                sizeOver.curve.curve.keys.push_back(made);
            }
        };
        // The size axis by axis, for a card that is not square: the least and the most a
        // particle is born with. What the size does over the life is read from X, and from Y
        // and Z as well where they do something else (Size over Lifetime, separate axes).
        vector3 sizeAxes{1.f, 1.f, 1.f};
        vector3 sizeAxesMax{1.f, 1.f, 1.f};
        struct AxisSize
        {
            Range born{1.f, 1.f};
            FloatOverLifetimeModule over;
        };
        AxisSize sizeY;
        AxisSize sizeZ;
        bool axesRead = false;
        // Runs what reads one axis (it writes `size` and `sizeOver`) for another axis.
        const auto otherAxis = [&](AxisSize& out, const std::function<void()>& read) {
            const Range keptSize = size;
            const FloatOverLifetimeModule keptOver = sizeOver;
            size = {1.f, 1.f};
            sizeOver = FloatOverLifetimeModule{};
            read();
            out.born = size;
            out.over = sizeOver;
            size = keptSize;
            sizeOver = keptOver;
        };
        switch (whole(scaling, "Type", 0))
        {
        case 0:
            sizeAxes = vec3Of(scaling, "Fixed/Scale", 1.f);
            sizeAxesMax = sizeAxes;
            size = {sizeAxes.x, sizeAxes.x};
            break;
        case 1:
        {
            const Range3 start = range3(scaling, "PVA/Scale", 1.f);
            const Range3 speed = range3(scaling, "PVA/Velocity", 0.f);
            const Range3 push = range3(scaling, "PVA/Acceleration", 0.f);
            moves(start.x, speed.x.mean(), push.x.mean());
            otherAxis(sizeY, [&]() { moves(start.y, speed.y.mean(), push.y.mean()); });
            otherAxis(sizeZ, [&]() { moves(start.z, speed.z.mean(), push.z.mean()); });
            axesRead = true;
            break;
        }
        case 2:
        {
            const Range3 start = range3(scaling, "Easing/Start", 1.f);
            const Range3 end = range3(scaling, "Easing/End", 1.f);
            size = start.x;
            grows(start.x.mean(), end.x.mean(), easingOf(scaling->child("Easing")));
            const CurveInterp ease = easingOf(scaling->child("Easing"));
            otherAxis(sizeY, [&]() {
                size = start.y;
                grows(start.y.mean(), end.y.mean(), ease);
            });
            otherAxis(sizeZ, [&]() {
                size = start.z;
                grows(start.z.mean(), end.z.mean(), ease);
            });
            axesRead = true;
            break;
        }
        case 3:
            moves(range(scaling, "SinglePVA/Scale", 1.f), range(scaling, "SinglePVA/Velocity", 0.f).mean(),
                  range(scaling, "SinglePVA/Acceleration", 0.f).mean());
            break;
        case 4:
        {
            const Range start = range(scaling, "SingleEasing/Start", 1.f);
            size = start;
            grows(start.mean(), range(scaling, "SingleEasing/End", 1.f).mean(), easingOf(scaling->child("SingleEasing")));
            break;
        }
        case 5:
            byCurve(scaling->at("FCurve/FCurve/Keys"), "X");
            otherAxis(sizeY, [&]() { byCurve(scaling->at("FCurve/FCurve/Keys"), "Y"); });
            otherAxis(sizeZ, [&]() { byCurve(scaling->at("FCurve/FCurve/Keys"), "Z"); });
            axesRead = true;
            break;
        case 6:
            byCurve(scaling->at("SingleFCurve/Keys"), "S");
            break;
        default:
            break;
        }
        // Y and Z follow X unless what they do over the life is something else.
        bool separateAxes = false;
        if (axesRead)
        {
            sizeAxes = {size.min, sizeY.born.min, sizeZ.born.min};
            sizeAxesMax = {size.max, sizeY.born.max, sizeZ.born.max};
            const auto same = [](const FloatOverLifetimeModule& a, const FloatOverLifetimeModule& b) {
                if (a.enabled != b.enabled || a.curve.curve.keys.size() != b.curve.curve.keys.size())
                {
                    return false;
                }
                for (std::size_t i = 0; i < a.curve.curve.keys.size(); ++i)
                {
                    const AnimCurve::Key& k = a.curve.curve.keys[i];
                    const AnimCurve::Key& l = b.curve.curve.keys[i];
                    if (std::fabs(k.t - l.t) > 1.0e-4f || std::fabs(k.v - l.v) > 1.0e-4f * std::max(1.f, std::fabs(k.v)) ||
                        k.interp != l.interp)
                    {
                        return false;
                    }
                }
                return true;
            };
            separateAxes = !same(sizeOver, sizeY.over) || !same(sizeOver, sizeZ.over);
        }
        const float bornScale = size.mean();

        // What is drawn. A file without the kind is a sprite.
        const int kind = from.child("IsRendered") && !flag(&from, "IsRendered", true) ? 0 : whole(drawing, "Type", 2);
        float base = 1.f;
        int billboard = 0;
        emitter.setRenderMode(ParticleRenderMode::Billboard);
        if (kind == 0)
        {
            emitter.setRenderMode(ParticleRenderMode::None);
        }
        else if (kind == 2)
        {
            billboard = whole(drawing, "Sprite/Billboard", 0);
            applyColor(name, drawing, "Sprite/ColorAll", emitter, lifeFrames);
            ParticleEmitter::CardCorners corners;
            if (whole(drawing, "Sprite/Color", 0) != 0)
            {
                // Ours go lower left, lower right, upper right, upper left.
                const char* which[4] = {"LL", "LR", "UR", "UL"};
                for (int c = 0; c < 4; ++c)
                {
                    const Rgba colour = rgbaOf(drawing->at((std::string("Sprite/Color_Fixed_") + which[c]).c_str()));
                    corners.color[c][0] = colour.r.mean();
                    corners.color[c][1] = colour.g.mean();
                    corners.color[c][2] = colour.b.mean();
                    corners.color[c][3] = colour.a.mean();
                }
                corners.enabled = true;
            }
            if (whole(drawing, "Sprite/Position", 0) != 0)
            {
                // Corners moved: a rectangle with its sides along the axes is a card of
                // that width and height. Its centre stays on the particle.
                const auto corner = [&](const char* which, float x, float y) {
                    const std::string at = std::string("Sprite/Position_Fixed_") + which;
                    return vector3{number(drawing, (at + "/X").c_str(), x), number(drawing, (at + "/Y").c_str(), y), 0.f};
                };
                const vector3 ll = corner("LL", -0.5f, -0.5f);
                const vector3 lr = corner("LR", 0.5f, -0.5f);
                const vector3 ul = corner("UL", -0.5f, 0.5f);
                const vector3 ur = corner("UR", 0.5f, 0.5f);
                const bool rectangle = std::fabs(ll.x - ul.x) < 1.0e-4f && std::fabs(lr.x - ur.x) < 1.0e-4f &&
                                       std::fabs(ll.y - lr.y) < 1.0e-4f && std::fabs(ul.y - ur.y) < 1.0e-4f &&
                                       ur.x - ul.x > 1.0e-4f && ul.y - ll.y > 1.0e-4f;
                if (rectangle)
                {
                    const float wide = ur.x - ul.x;
                    const float tall = ul.y - ll.y;
                    sizeAxes.x *= wide;
                    sizeAxesMax.x *= wide;
                    sizeAxes.y *= tall;
                    sizeAxesMax.y *= tall;
                    if (std::fabs(ur.x + ul.x) > 1.0e-4f || std::fabs(ul.y + ll.y) > 1.0e-4f)
                    {
                        // Its centre off the particle, in sizes of the card.
                        emitter.setPivot((ur.x + ul.x) * 0.5f / wide, (ul.y + ll.y) * 0.5f / tall);
                    }
                }
                else
                {
                    // Any four corners: the card's own, in card sizes.
                    const vector3 at[4] = {ll, lr, ur, ul};
                    for (int c = 0; c < 4; ++c)
                    {
                        corners.position[c][0] = at[c].x;
                        corners.position[c][1] = at[c].y;
                    }
                    corners.enabled = true;
                }
            }
            if (corners.enabled)
            {
                emitter.setCorners(corners);
            }
            if (std::fabs(sizeAxes.y - sizeAxes.x) > 1.0e-5f || std::fabs(sizeAxesMax.y - sizeAxesMax.x) > 1.0e-5f)
            {
                emitter.setSize3D(true);
                emitter.setSize3DMin(sizeAxes * unit);
                emitter.setSize3DMax(sizeAxesMax * unit);
            }
        }
        else if (kind == 3 || kind == 6)
        {
            // A strip through the particles of each source, and no card.
            emitter.setRenderMode(ParticleRenderMode::None);
            ParticleEmitter::RibbonSettings ribbon;
            ribbon.enabled = true;
            ribbon.sizeAffectsWidth = true;
            ribbon.width = 1.f;
            const Xml* strip = drawing ? drawing->child(kind == 3 ? "Ribbon" : "Track") : nullptr;
            ribbon.smooth = std::max(0, std::min(8, whole(strip, "SplineDivision", 1) - 1));
            if (whole(drawing, "TextureUVType/Type", 0) != 0)
            {
                ribbon.uv = ParticleEmitter::RibbonUv::Tile;
                ribbon.tileLength = std::max(0.01f, number(drawing, "TextureUVType/TileLength", 1.f) * unit);
            }
            if (kind == 3)
            {
                applyColor(name, drawing, "Ribbon/ColorAll", emitter, lifeFrames);
                ribbon.width = std::fabs(number(strip, "Position_Fixed_R", 0.5f) - number(strip, "Position_Fixed_L", -0.5f));
            }
            else
            {
                ribbon.widthHead = number(strip, "TrackSizeFor_Fixed", 1.f);
                ribbon.widthMiddle = number(strip, "TrackSizeMiddle_Fixed", 1.f);
                ribbon.widthTail = number(strip, "TrackSizeBack_Fixed", 1.f);
                // Six colours: left, centre and right, at the ends of the strip and half way
                // along it. Fixed ones go to the ribbon's own; one that changes over the life
                // is the centre's, on the whole strip.
                const char* parts[6] = {"ColorLeft", "ColorCenter", "ColorRight", "ColorLeftMiddle", "ColorCenterMiddle", "ColorRightMiddle"};
                float* tints[6] = {ribbon.leftColor, ribbon.centerColor, ribbon.rightColor,
                                   ribbon.leftMiddleColor, ribbon.centerMiddleColor, ribbon.rightMiddleColor};
                bool allFixed = true;
                for (const char* part : parts)
                {
                    allFixed = allFixed && whole(strip, part, 0) == 0;
                }
                if (allFixed)
                {
                    for (int i = 0; i < 6; ++i)
                    {
                        const Rgba colour = rgbaOf(strip ? strip->child((std::string(parts[i]) + "_Fixed").c_str()) : nullptr);
                        tints[i][0] = colour.r.mean();
                        tints[i][1] = colour.g.mean();
                        tints[i][2] = colour.b.mean();
                        tints[i][3] = colour.a.mean();
                    }
                    ribbon.colors = true;
                    emitter.setColor({1.f, 1.f, 1.f});
                    emitter.setAlphaStart(1.f);
                }
                else
                {
                    applyColor(name, drawing, "Track/ColorCenter", emitter, lifeFrames);
                    note(name, "track with colours that change over the life: the centre's colour on the whole strip");
                }
            }
            emitter.setRibbon(ribbon);
        }
        else if (kind == 4)
        {
            const Xml* shape = drawing ? drawing->child("Ring") : nullptr;
            billboard = whole(shape, "Billboard", 2);
            ParticleEmitter::RingSettings ring;
            ring.enabled = true;
            ring.uv = ParticleEmitter::RingUv::Strip;
            ring.segments = std::max(3, std::min(128, whole(shape, "VertexCount", 16)));
            // Outer and inner: a radius and a height each, fixed, moving or eased.
            const auto edge = [&](const char* which, float fallback, float& radiusStart, float& radiusEnd, float& height) {
                const std::string key(which);
                const int how = whole(shape, key.c_str(), 0);
                const Xml* fixed = shape ? shape->at((key + "_Fixed/Location").c_str()) : nullptr;
                radiusStart = radiusEnd = numberOf(fixed ? fixed->child("X") : nullptr, fallback);
                height = numberOf(fixed ? fixed->child("Y") : nullptr, 0.f);
                if (how == 1)
                {
                    const Xml* pva = shape ? shape->at((key + "_PVA").c_str()) : nullptr;
                    radiusStart = rangeOf(pva ? pva->at("Location/X") : nullptr, fallback).mean();
                    height = rangeOf(pva ? pva->at("Location/Y") : nullptr, 0.f).mean();
                    const float velocity = rangeOf(pva ? pva->at("Velocity/X") : nullptr, 0.f).mean();
                    const float acceleration = rangeOf(pva ? pva->at("Acceleration/X") : nullptr, 0.f).mean();
                    radiusEnd = radiusStart + velocity * lifeFrames + 0.5f * acceleration * lifeFrames * lifeFrames;
                }
                else if (how == 2)
                {
                    const Xml* easing = shape ? shape->at((key + "_Easing").c_str()) : nullptr;
                    radiusStart = rangeOf(easing ? easing->at("Start/X") : nullptr, fallback).mean();
                    radiusEnd = rangeOf(easing ? easing->at("End/X") : nullptr, fallback).mean();
                    height = rangeOf(easing ? easing->at("Start/Y") : nullptr, 0.f).mean();
                }
            };
            float outerStart = 2.f, outerEnd = 2.f, outerHeight = 0.f;
            float innerStart = 1.f, innerEnd = 1.f, innerHeight = 0.f;
            edge("Outer", 2.f, outerStart, outerEnd, outerHeight);
            edge("Inner", 1.f, innerStart, innerEnd, innerHeight);
            const float widest = std::max(1.0e-4f, std::max(std::fabs(outerStart), std::fabs(outerEnd)));
            // The particle's size is the outer diameter; what the outer radius does over the
            // life multiplies whatever the scale does.
            base = 2.f * widest;
            const float ratioStart = std::fabs(outerStart) / widest;
            const float ratioEnd = std::fabs(outerEnd) / widest;
            if (std::fabs(ratioEnd - ratioStart) > 1.0e-4f)
            {
                if (sizeOver.enabled)
                {
                    // Both: the scale's curve times what the radius does, at nine points.
                    FloatOverLifetimeModule both;
                    both.enabled = true;
                    both.curve.mode = CurveMode::Curve;
                    for (int i = 0; i <= 8; ++i)
                    {
                        const float t = static_cast<float>(i) / 8.f;
                        AnimCurve::Key key{t, sizeOver.curve.evaluate(t) * (ratioStart + (ratioEnd - ratioStart) * t)};
                        both.curve.curve.keys.push_back(key);
                    }
                    sizeOver = both;
                }
                else
                {
                    sizeOver.enabled = true;
                    sizeOver.curve.mode = CurveMode::Curve;
                    AnimCurve::Key head{0.f, ratioStart};
                    AnimCurve::Key tail{1.f, ratioEnd};
                    sizeOver.curve.curve.keys = {head, tail};
                }
            }
            if (axesRead && std::fabs(ratioEnd - ratioStart) > 1.0e-4f)
            {
                // The other two axes grow with the radius as well.
                for (AxisSize* axis : {&sizeY, &sizeZ})
                {
                    FloatOverLifetimeModule both;
                    both.enabled = true;
                    both.curve.mode = CurveMode::Curve;
                    for (int i = 0; i <= 8; ++i)
                    {
                        const float t = static_cast<float>(i) / 8.f;
                        const float own = axis->over.enabled ? axis->over.curve.evaluate(t) : 1.f;
                        AnimCurve::Key key{t, own * (ratioStart + (ratioEnd - ratioStart) * t)};
                        both.curve.curve.keys.push_back(key);
                    }
                    axis->over = both;
                }
            }
            if (std::fabs(sizeAxes.y - sizeAxes.x) > 1.0e-5f || std::fabs(sizeAxesMax.y - sizeAxesMax.x) > 1.0e-5f)
            {
                // Wider than it is tall: an ellipse.
                emitter.setSize3D(true);
                emitter.setSize3DMin(sizeAxes * (base * unit));
                emitter.setSize3DMax(sizeAxesMax * (base * unit));
            }
            const float innerAtStart = std::fabs(outerStart) > 1.0e-5f ? std::min(1.f, std::fabs(innerStart / outerStart)) : 0.f;
            const float innerAtEnd = std::fabs(outerEnd) > 1.0e-5f ? std::min(1.f, std::fabs(innerEnd / outerEnd)) : innerAtStart;
            ring.inner.constant = innerAtStart;
            if (std::fabs(innerAtEnd - innerAtStart) > 1.0e-4f)
            {
                ring.inner.mode = CurveMode::Curve;
                AnimCurve::Key head{0.f, innerAtStart};
                AnimCurve::Key tail{1.f, innerAtEnd};
                ring.inner.curve.keys = {head, tail};
            }
            ring.innerHeight = innerHeight / widest;
            ring.outerHeight = outerHeight / widest;
            ring.middle = std::max(0.f, std::min(1.f, number(shape, "CenterRatio_Fixed", 0.5f)));
            if (whole(shape, "RingShape/Type", 0) == 1)
            {
                ring.arc = std::max(1.f, std::min(360.f, std::fabs(number(shape, "RingShape/Crescent/EndingAngle_Fixed", 360.f) -
                                                                    number(shape, "RingShape/Crescent/StartingAngle_Fixed", 0.f))));
            }
            else
            {
                ring.arc = std::max(1.f, std::min(360.f, number(shape, "ViewingAngle_Fixed", 360.f)));
            }
            // Each of the three fixed, random between two, or going from one to another
            // over the life; ours has one way for the three, so a fixed one is the same at
            // both ends, and with random and eased together the eased wins.
            bool anyRandom = false;
            bool anyEased = false;
            for (const char* which : {"OuterColor", "CenterColor", "InnerColor"})
            {
                anyRandom = anyRandom || whole(shape, which, 0) == 1;
                anyEased = anyEased || whole(shape, which, 0) == 2;
            }
            const auto edgeColor = [&](const char* which, float fallbackAlpha, float* out, float* outEnd) {
                const std::string key(which);
                const int how = whole(shape, key.c_str(), 0);
                const auto put = [](float* to, const vector3& rgb, float a) {
                    to[0] = rgb.x;
                    to[1] = rgb.y;
                    to[2] = rgb.z;
                    to[3] = a;
                };
                if (how == 2)
                {
                    const Rgba from = rgbaOf(shape ? shape->at((key + "_Easing/Start").c_str()) : nullptr, fallbackAlpha);
                    const Rgba to = rgbaOf(shape ? shape->at((key + "_Easing/End").c_str()) : nullptr, fallbackAlpha);
                    put(out, from.mean(), from.a.mean());
                    put(outEnd, to.mean(), to.a.mean());
                }
                else if (how == 1 && !anyEased)
                {
                    const Rgba colour = rgbaOf(shape ? shape->at((key + "_Random").c_str()) : nullptr, fallbackAlpha);
                    put(out, colour.low(), colour.a.min);
                    put(outEnd, colour.high(), colour.a.max);
                }
                else
                {
                    const Rgba colour = rgbaOf(shape ? shape->at((key + (how == 1 ? "_Random" : "_Fixed")).c_str()) : nullptr, fallbackAlpha);
                    put(out, colour.mean(), colour.a.mean());
                    put(outEnd, colour.mean(), colour.a.mean());
                    if (how == 1)
                    {
                        note(name, "ring with a random colour and an eased one: the random one imported as its middle");
                    }
                }
            };
            edgeColor("OuterColor", 0.f, ring.outerColor, ring.outerColorEnd);
            edgeColor("CenterColor", 255.f, ring.middleColor, ring.middleColorEnd);
            edgeColor("InnerColor", 0.f, ring.innerColor, ring.innerColorEnd);
            ring.colorMode = anyEased ? ParticleEmitter::RingColors::OverLife
                                      : anyRandom ? ParticleEmitter::RingColors::Random : ParticleEmitter::RingColors::Fixed;
            emitter.setRing(ring);
            emitter.setColor({1.f, 1.f, 1.f});
        }
        else if (kind == 5)
        {
            const Xml* model = drawing ? drawing->child("Model") : nullptr;
            billboard = whole(model, "Billboard", 2);
            applyColor(name, drawing, "Model/Color", emitter, lifeFrames);
            std::string meshId;
            if (whole(model, "ModelReference", 0) != 0)
            {
                note(name, "procedural or external model not imported: the node draws nothing");
            }
            else
            {
                meshId = meshFor(name, model && model->child("Model") ? model->child("Model")->text : std::string());
            }
            if (meshId.empty())
            {
                emitter.setRenderMode(ParticleRenderMode::None);
            }
            else
            {
                emitter.setRenderMode(ParticleRenderMode::Mesh);
                emitter.setMeshId(meshId);
                // Drawn, not a body of the physics.
                emitter.setMeshCollider(ParticleMeshCollider::None);
                if (std::fabs(sizeAxes.y - sizeAxes.x) > 1.0e-5f || std::fabs(sizeAxes.z - sizeAxes.x) > 1.0e-5f ||
                    std::fabs(sizeAxesMax.y - sizeAxesMax.x) > 1.0e-5f || std::fabs(sizeAxesMax.z - sizeAxesMax.x) > 1.0e-5f)
                {
                    emitter.setSize3D(true);
                    emitter.setSize3DMin(sizeAxes * unit);
                    emitter.setSize3DMax(sizeAxesMax * unit);
                }
            }
        }
        else
        {
            emitter.setRenderMode(ParticleRenderMode::None);
            note(name, "this kind of drawing not imported: the node draws nothing");
        }
        emitter.setSizeMin(std::max(0.f, size.min) * base * unit);
        emitter.setSizeMax(std::max(0.f, size.max) * base * unit);
        // Cards and models: a ring's size is its diameter and a ribbon's its width.
        if (separateAxes && (kind == 2 || kind == 4 || kind == 5))
        {
            const auto whole1 = [](FloatOverLifetimeModule module) {
                if (!module.enabled)
                {
                    // Nothing over the life on this axis: it stays as it was born.
                    module.curve = FloatCurve{};
                    module.curve.constant = 1.f;
                }
                module.enabled = true;
                return module;
            };
            sizeOver = whole1(sizeOver);
            emitter.setSizeSeparateAxes(true);
            emitter.setSizeOverLifetimeY(whole1(sizeY.over));
            emitter.setSizeOverLifetimeZ(whole1(sizeZ.over));
        }
        if (sizeOver.enabled)
        {
            emitter.setSizeOverLifetime(sizeOver);
        }

        // Which way it faces, and its turn. The turn in three axes is read for every node:
        // one that is not drawn still hands it to the nodes under it.
        {
            const Xml* rotation = from.child("RotationValues");
            const int how = whole(rotation, "Type", 0);
            ParticleEmitter::Rotation3D turn;
            int follows = 0;
            // The same about Z alone, for the kinds that face the camera.
            Range start;
            Range spin;
            bool planar = true;
            const auto axisOf = [&](const char* path) {
                const Xml* element = rotation ? rotation->at(path) : nullptr;
                Range3 axis;
                axis.x = rangeOf(element ? element->child("X") : nullptr, 0.f);
                axis.y = rangeOf(element ? element->child("Y") : nullptr, 1.f);
                axis.z = rangeOf(element ? element->child("Z") : nullptr, 0.f);
                turn.aboutAxis = true;
                turn.axisMin = axis.low();
                turn.axisMax = axis.high();
            };
            switch (how)
            {
            case 0:
                turn.startMin = turn.startMax = vec3Of(rotation, "Fixed/Rotation", 0.f);
                start = {turn.startMin.z, turn.startMin.z};
                break;
            case 1:
            {
                const Range3 angle = range3(rotation, "PVA/Rotation", 0.f);
                const Range3 velocity = range3(rotation, "PVA/Velocity", 0.f);
                const Range3 acceleration = range3(rotation, "PVA/Acceleration", 0.f);
                turn.startMin = angle.low();
                turn.startMax = angle.high();
                turn.velocityMin = velocity.low() * kFps;
                turn.velocityMax = velocity.high() * kFps;
                turn.accelerationMin = acceleration.low() * (kFps * kFps);
                turn.accelerationMax = acceleration.high() * (kFps * kFps);
                start = angle.z;
                spin = velocity.z;
                break;
            }
            case 2:
            {
                const Xml* easing = rotation->child("Easing");
                const Range3 angle = range3(rotation, "Easing/Start", 0.f);
                const Range3 end = range3(rotation, "Easing/End", 0.f);
                turn.curves = true;
                easedCurve(angle.x, end.x, axisEase(easing, "TypeX"), 1.f, turn.x);
                easedCurve(angle.y, end.y, axisEase(easing, "TypeY"), 1.f, turn.y);
                easedCurve(angle.z, end.z, axisEase(easing, "TypeZ"), 1.f, turn.z);
                start = angle.z;
                const float perFrame = (end.z.mean() - angle.z.mean()) / std::max(1.f, lifeFrames);
                spin = {perFrame, perFrame};
                break;
            }
            case 3:
            {
                axisOf("AxisPVA/Axis");
                const Range angle = range(rotation, "AxisPVA/Rotation", 0.f);
                const Range velocity = range(rotation, "AxisPVA/Velocity", 0.f);
                const Range acceleration = range(rotation, "AxisPVA/Acceleration", 0.f);
                turn.startMin.x = angle.min;
                turn.startMax.x = angle.max;
                turn.velocityMin.x = velocity.min * kFps;
                turn.velocityMax.x = velocity.max * kFps;
                turn.accelerationMin.x = acceleration.min * (kFps * kFps);
                turn.accelerationMax.x = acceleration.max * (kFps * kFps);
                planar = false;
                break;
            }
            case 4:
            {
                axisOf("AxisEasing/Axis");
                const Xml* easing = rotation->at("AxisEasing/Easing");
                turn.curves = true;
                easedCurve(range(easing, "Start", 0.f), range(easing, "End", 0.f), easingOf(easing), 1.f, turn.x);
                planar = false;
                break;
            }
            case 5:
            {
                const Xml* keys = rotation->at("RotationFCurve/FCurve/Keys");
                const bool x = channelCurve(keys, "X", 1.f, turn.x);
                const bool y = channelCurve(keys, "Y", 1.f, turn.y);
                const bool z = channelCurve(keys, "Z", 1.f, turn.z);
                turn.curves = x || y || z;
                planar = false;
                break;
            }
            case 6:
            case 7:
                // To the camera, or along where it goes: the frame it stands in.
                follows = how;
                planar = false;
                break;
            default:
                note(name, "this kind of rotation not imported");
                planar = false;
                break;
            }
            const bool turning = turn.curves || turn.startMin.lengthSquared() > 0.f || turn.startMax.lengthSquared() > 0.f ||
                                 turn.velocityMin.lengthSquared() > 0.f || turn.velocityMax.lengthSquared() > 0.f ||
                                 turn.accelerationMin.lengthSquared() > 0.f || turn.accelerationMax.lengthSquared() > 0.f;
            const auto turns = [&](const Range& angle, const Range& perFrame) {
                emitter.setRotationMin(angle.min);
                emitter.setRotationMax(angle.max);
                if (std::fabs(perFrame.min) > 1.0e-6f || std::fabs(perFrame.max) > 1.0e-6f)
                {
                    FloatOverLifetimeModule module;
                    module.enabled = true;
                    module.curve.mode = perFrame.random() ? CurveMode::RandomConstants : CurveMode::Constant;
                    module.curve.constant = perFrame.min * kFps;
                    module.curve.constantMax = perFrame.max * kFps;
                    emitter.setRotationOverLifetime(module);
                }
            };
            // A card of ours with a turn in three axes stands in space, so a sprite that
            // faces the camera cannot have one: its turn is not handed to the nodes under it.
            bool stands = false;
            bool facing = false;
            if (kind == 2 || kind == 4)
            {
                if (billboard == 1)
                {
                    emitter.setRenderMode(ParticleRenderMode::VerticalBillboard);
                }
                else if (billboard == 3)
                {
                    facing = true;
                    if (planar)
                    {
                        turns(start, spin);
                    }
                    else if (turning)
                    {
                        note(name, "this kind of rotation on a sprite that faces the camera not imported");
                    }
                }
                else if (billboard == 4)
                {
                    emitter.setRenderMode(ParticleRenderMode::StretchedBillboard);
                    emitter.setLengthScale(1.f);
                    note(name, "directional billboard imported as a stretched one");
                }
                else if (billboard == 2)
                {
                    stands = true;
                }
                else
                {
                    facing = true;
                }
            }
            else if (kind == 5 && emitter.renderMode() == ParticleRenderMode::Mesh)
            {
                stands = true;
                if (billboard == 0 || billboard == 3)
                {
                    emitter.setRenderAlignment(ParticleRenderAlignment::View);
                    if (billboard == 0)
                    {
                        turn = ParticleEmitter::Rotation3D{};
                    }
                }
                else if (billboard != 2)
                {
                    note(name, "model that turns to the camera about an axis imported standing in space");
                }
            }
            if (follows == 6)
            {
                emitter.setRenderAlignment(ParticleRenderAlignment::View);
            }
            else if (follows == 7)
            {
                emitter.setRenderAlignment(ParticleRenderAlignment::Velocity);
            }
            if (stands || (turning && !facing))
            {
                turn.enabled = true;
                emitter.setRotation3D(turn);
            }
            else if (turning && facing && from.child("Children") && !from.child("Children")->children.empty())
            {
                note(name, "turn of a sprite that faces the camera not handed to the nodes under it");
            }
        }

        // Blend, fades, texture.
        switch (whole(render, "AlphaBlend", 1))
        {
        case 0:
            emitter.setShading(ParticleShading::Opaque);
            break;
        case 2:
            emitter.setShading(ParticleShading::Additive);
            break;
        case 4:
            emitter.setShading(ParticleShading::Multiply);
            break;
        case 3:
            emitter.setShading(ParticleShading::Subtract);
            break;
        default:
            emitter.setShading(ParticleShading::Alpha);
            break;
        }
        const float fadeIn = whole(render, "FadeInType", 0) == 1 ? number(render, "FadeIn/Frame", 1.f) : 0.f;
        const int fadeOutKind = whole(render, "FadeOutType", 0);
        const float fadeOut = fadeOutKind == 1 ? number(render, "FadeOut/Frame", 1.f) : 0.f;
        if (fadeOutKind == 2)
        {
            note(name, "fade after it is removed not imported");
        }
        if (fadeIn > 0.f || fadeOut > 0.f)
        {
            FloatOverLifetimeModule fade;
            fade.enabled = true;
            fade.curve.mode = CurveMode::Curve;
            float in = std::min(1.f, fadeIn / std::max(1.f, lifeFrames));
            float out = std::max(0.f, 1.f - fadeOut / std::max(1.f, lifeFrames));
            if (in > out)
            {
                in = out = (in + out) * 0.5f;
            }
            if (fadeIn > 0.f)
            {
                fade.curve.curve.keys.push_back(AnimCurve::Key{0.f, 0.f});
            }
            fade.curve.curve.keys.push_back(AnimCurve::Key{in, 1.f});
            if (fadeOut > 0.f)
            {
                fade.curve.curve.keys.push_back(AnimCurve::Key{out, 1.f});
                fade.curve.curve.keys.push_back(AnimCurve::Key{1.f, 0.f});
            }
            emitter.setAlphaOverLifetime(fade);
        }
        std::string shown;
        // The part of the texture a card shows (a place and a size in pixels) as a cell of
        // a sheet, when the texture's size is known and the part falls on a grid of it.
        const auto cellOf = [&](const Xml* part, int& columns, int& rows, int& first) {
            const auto size = pixels.find(shown);
            const float w = number(part, "Size/X", 0.f);
            const float h = number(part, "Size/Y", 0.f);
            if (size == pixels.end() || w <= 0.f || h <= 0.f)
            {
                return false;
            }
            const float across = static_cast<float>(size->second.first) / w;
            const float down = static_cast<float>(size->second.second) / h;
            const float col = number(part, "Start/X", 0.f) / w;
            const float row = number(part, "Start/Y", 0.f) / h;
            for (const float value : {across, down, col, row})
            {
                if (std::fabs(value - std::round(value)) > 0.02f || value < -0.01f)
                {
                    return false;
                }
            }
            columns = std::max(1, static_cast<int>(std::round(across)));
            rows = std::max(1, static_cast<int>(std::round(down)));
            if (static_cast<int>(std::round(col)) >= columns || static_cast<int>(std::round(row)) >= rows)
            {
                return false;
            }
            first = static_cast<int>(std::round(row)) * columns + static_cast<int>(std::round(col));
            return true;
        };
        if (kind != 0)
        {
            std::string named = render && render->child("ColorTexture") ? render->child("ColorTexture")->text : std::string();
            if (named.empty() && drawing)
            {
                // Before 1.0 the texture was with what is drawn.
                for (const char* path : {"Sprite/ColorTexture", "Ribbon/ColorTexture", "Ring/ColorTexture", "Track/ColorTexture", "Model/ColorTexture"})
                {
                    const Xml* old = drawing->at(path);
                    named = old && named.empty() ? old->text : named;
                }
            }
            emitter.setTextureFile(textureFor(name, named));
            shown = named;
            if (named.empty() && emitter.renderMode() == ParticleRenderMode::Mesh)
            {
                // A model with no texture is its vertex colours on white; an emitter of
                // ours with none draws the soft dot of a spark.
                emitter.setTextureFile(whiteTexture());
            }
            if (flag(render, "Distortion", false))
            {
                // The texture's red and green push what is behind, as ours does.
                emitter.setShader("particle_distortion");
            }
        }
        emitter.setEmission(std::max(0.f, number(render, "EmissiveScaling", 1.f)));
        emitter.setFlipU(number(render, "UVFlipHorizontalProbability", 0.f) / 100.f);
        switch (whole(render, "UV", 0))
        {
        case 2:
        {
            const Xml* sheet = render->at("UVAnimation/AnimationParams") ? render->at("UVAnimation/AnimationParams") : render->child("UVAnimation");
            int columns = std::max(1, whole(sheet, "FrameCountX", 1));
            int rows = std::max(1, whole(sheet, "FrameCountY", 1));
            const int cells = columns * rows;
            // The frames are cells of the size given, from the place given: on a texture
            // with more cells than the animation uses, the sheet is the texture's.
            int gridColumns = 0;
            int gridRows = 0;
            int cell = 0;
            if (kind == 2 && cellOf(sheet, gridColumns, gridRows, cell) &&
                (gridColumns != columns || gridRows != rows || cell != 0))
            {
                if (rows == 1 || (cell % gridColumns == 0 && columns == gridColumns))
                {
                    columns = gridColumns;
                    rows = gridRows;
                    emitter.setStartFrame(cell);
                }
                else
                {
                    note(name, "animation over a part of the texture's cells: imported over the whole texture");
                }
            }
            const Xml* length = sheet ? sheet->child("FrameLength") : nullptr;
            const float frames = std::max(1.f, length && length->children.empty() ? numberOf(length, 1.f) : number(length, "Value", 1.f));
            emitter.setColumns(columns);
            emitter.setRows(rows);
            emitter.setFrameCount(cells);
            emitter.setFps(kFps / frames);
            emitter.setSheetLoop(whole(sheet, "LoopType", 0) != 0);
            emitter.setFrameBlend(whole(render, "UVAnimation/FlipbookInterpolationType", 0) == 1);
            break;
        }
        case 3:
        {
            // Pixels a frame over the part of the texture shown: turns a second.
            const vector3 part = range3(render, "UVScroll/Size", 0.f).mean();
            const vector3 speed = range3(render, "UVScroll/Speed", 0.f).mean();
            if (part.x > 0.f && part.y > 0.f)
            {
                emitter.setUvScroll(speed.x / part.x * kFps, speed.y / part.y * kFps);
            }
            else
            {
                note(name, "texture scroll without a size not imported");
            }
            break;
        }
        case 1:
        {
            int columns = 1;
            int rows = 1;
            int cell = 0;
            if ((kind == 2 || kind == 4 || kind == 5) && cellOf(render->child("UVFixed"), columns, rows, cell))
            {
                // One cell of a sheet, kept for the whole life.
                emitter.setColumns(columns);
                emitter.setRows(rows);
                emitter.setFrameCount(1);
                emitter.setStartFrame(cell);
            }
            else
            {
                // Not a cell of a grid, or on a ribbon: the part itself, in shares of the texture.
                const Xml* part = render->child("UVFixed");
                const auto known = pixels.find(shown);
                const float w = number(part, "Size/X", 0.f);
                const float h = number(part, "Size/Y", 0.f);
                if (known != pixels.end() && w > 0.f && h > 0.f && known->second.first > 0 && known->second.second > 0)
                {
                    const float wide = static_cast<float>(known->second.first);
                    const float tall = static_cast<float>(known->second.second);
                    emitter.setUvRect(number(part, "Start/X", 0.f) / wide, number(part, "Start/Y", 0.f) / tall, w / wide, h / tall);
                }
                else
                {
                    note(name, "a part of a texture whose size is not known not imported: the whole texture drawn");
                }
            }
            break;
        }
        case 4:
            note(name, "texture coordinates by curve not imported");
            break;
        default:
            break;
        }
        if (whole(render, "Material", 0) != 0 && kind != 0)
        {
            note(name, "material not imported: drawn with the particle shader");
        }

        if (const Xml* advanced = from.child("AdvancedRendererCommonValuesValues"))
        {
            if (flag(advanced, "AlphaTextureParam/Enabled", false))
            {
                ParticleEmitter::SecondTexture second;
                const Xml* texture = advanced->at("AlphaTextureParam/Texture");
                second.file = textureFor(name, texture ? texture->text : std::string());
                second.mode = ParticleEmitter::SecondTextureMode::Mask;
                emitter.setSecondTexture(second);
            }
            if (flag(advanced, "SoftParticleParams/Enabled", false))
            {
                emitter.setSoftDistance(number(advanced, "SoftParticleParams/Distance", 0.f) * unit);
            }
            // One more texture is what an emitter of ours has: the alpha texture first, then
            // the one that bends the coordinates, then the one mixed in.
            const bool masked = flag(advanced, "AlphaTextureParam/Enabled", false);
            const bool bent = flag(advanced, "UVDistortionTextureParam/Enabled", false);
            const bool mixed = flag(advanced, "BlendTextureParams/Enabled", false);
            if (bent && !masked)
            {
                ParticleEmitter::SecondTexture second;
                const Xml* texture = advanced->at("UVDistortionTextureParam/Texture");
                second.file = textureFor(name, texture ? texture->text : std::string());
                second.mode = ParticleEmitter::SecondTextureMode::Distort;
                second.strength = number(advanced, "UVDistortionTextureParam/UVDistortionIntensity", 0.01f);
                emitter.setSecondTexture(second);
            }
            else if (mixed && !masked)
            {
                ParticleEmitter::SecondTexture second;
                const Xml* texture = advanced->at("BlendTextureParams/BlendTextureParam/Texture");
                second.file = textureFor(name, texture ? texture->text : std::string());
                switch (whole(advanced, "BlendTextureParams/BlendTextureParam/BlendType", 0))
                {
                case 1:
                    second.mode = ParticleEmitter::SecondTextureMode::Add;
                    break;
                case 2:
                    second.mode = ParticleEmitter::SecondTextureMode::Subtract;
                    break;
                case 3:
                    second.mode = ParticleEmitter::SecondTextureMode::Multiply;
                    break;
                default:
                    second.mode = ParticleEmitter::SecondTextureMode::Blend;
                    break;
                }
                emitter.setSecondTexture(second);
            }
            if ((masked ? 1 : 0) + (bent ? 1 : 0) + (mixed ? 1 : 0) > 1)
            {
                note(name, std::string("more than one extra texture: only ") + (masked ? "the alpha texture" : "the one that bends the coordinates") + " imported");
            }
            if (flag(advanced, "AlphaCutoffParam/Enabled", false))
            {
                // Cut where the texture's alpha is under a threshold that moves over the life.
                const Xml* cut = advanced->child("AlphaCutoffParam");
                ParticleEmitter::CutoffSettings cutoff;
                cutoff.enabled = true;
                const auto line = [&](std::initializer_list<std::pair<float, float>> points) {
                    cutoff.threshold.mode = CurveMode::Curve;
                    for (const auto& point : points)
                    {
                        AnimCurve::Key key{std::max(0.f, std::min(1.f, point.first)), std::max(0.f, std::min(1.f, point.second))};
                        cutoff.threshold.curve.keys.push_back(key);
                    }
                };
                switch (whole(cut, "Type", 0))
                {
                case 0:
                    cutoff.threshold.mode = CurveMode::Constant;
                    cutoff.threshold.constant = number(cut, "Fixed/Threshold", 0.f);
                    break;
                case 1:
                {
                    const float whole1 = std::max(1.f, lifeFrames);
                    const float second = range(cut, "FourPointInterpolation/TransitionFrameNum", 0.f).mean() / whole1;
                    const float third = 1.f - range(cut, "FourPointInterpolation/TransitionFrameNum2", 0.f).mean() / whole1;
                    line({{0.f, range(cut, "FourPointInterpolation/BeginThreshold", 0.f).mean()},
                          {std::min(second, third), range(cut, "FourPointInterpolation/No2Threshold", 0.f).mean()},
                          {std::max(second, third), range(cut, "FourPointInterpolation/No3Threshold", 0.f).mean()},
                          {1.f, range(cut, "FourPointInterpolation/EndThreshold", 0.f).mean()}});
                    break;
                }
                case 2:
                    line({{0.f, range(cut, "Easing/Start", 0.f).mean()}, {1.f, range(cut, "Easing/End", 1.f).mean()}});
                    cutoff.threshold.curve.keys[0].interp = easingOf(cut->child("Easing"));
                    break;
                default:
                    cutoff.enabled = false;
                    note(name, "alpha cutoff by curve not imported");
                    break;
                }
                cutoff.edgeWidth = number(cut, "EdgeParam/EdgeThreshold", 0.f);
                const Rgba edge = rgbaOf(cut ? cut->at("EdgeParam/EdgeColor") : nullptr);
                cutoff.edgeColor = edge.mean();
                cutoff.edgeIntensity = number(cut, "EdgeParam/EdgeColorScaling", 1.f);
                if (cutoff.enabled)
                {
                    emitter.setCutoff(cutoff);
                }
            }
            if (flag(advanced, "FalloffParam/Enabled", false))
            {
                note(name, "colour by the angle of view (falloff) not imported");
            }
        }

        if (const Xml* kill = from.child("KillRulesValues"))
        {
            ParticleEmitter::KillRule rule;
            switch (whole(kill, "Type", 0))
            {
            case 1:
                rule.shape = ParticleEmitter::KillShape::Box;
                rule.center = vec3Of(kill, "BoxCenter", 0.f) * unit;
                rule.size = vec3Of(kill, "BoxSize", 0.5f) * unit;
                rule.killInside = flag(kill, "BoxIsKillInside", false);
                break;
            case 2:
            {
                const int axis = whole(kill, "PlaneAxis", 2);
                const float sign = axis % 2 == 0 ? 1.f : -1.f;
                rule.shape = ParticleEmitter::KillShape::Plane;
                rule.normal = {axis / 2 == 0 ? sign : 0.f, axis / 2 == 1 ? sign : 0.f, axis / 2 == 2 ? sign : 0.f};
                rule.center = rule.normal * (number(kill, "PlaneOffset", 1.f) * unit);
                // Ours dies on the side the normal points away from; Effekseer's past the offset.
                rule.normal = rule.normal * -1.f;
                break;
            }
            case 3:
                rule.shape = ParticleEmitter::KillShape::Sphere;
                rule.center = vec3Of(kill, "SphereCenter", 0.f) * unit;
                rule.size = {number(kill, "SphereRadius", 1.f) * unit, 0.f, 0.f};
                rule.killInside = flag(kill, "SphereIsKillInside", false);
                break;
            default:
                break;
            }
            emitter.setKillRule(rule);
        }
        if (const Xml* sound = from.child("SoundValues"))
        {
            if (whole(sound, "Type", 0) != 0)
            {
                note(name, "sound not imported");
            }
        }

        // From the start: bursts set on an emitter already playing count as fired.
        emitter.restart();

        if (const Xml* below = from.child("Children"))
        {
            for (const Xml& one : below->children)
            {
                if (one.name == "Node")
                {
                    build(one, node, true, live, bornScale);
                }
            }
        }
    }
};

} // namespace

bool readEffekseerModel(const std::uint8_t* bytes, std::size_t size, Mesh& mesh, int* frames)
{
    // version; a scale nobody reads (versions 2, and 5 on); a count kept for old readers;
    // the number of frames (5 on); then, a frame: its vertices and its triangles.
    std::size_t at = 0;
    const auto take = [&](void* out, std::size_t count) {
        if (!bytes || at + count > size)
        {
            return false;
        }
        std::memcpy(out, bytes + at, count);
        at += count;
        return true;
    };
    std::int32_t version = 0;
    if (!take(&version, 4) || version < 0 || version > 6)
    {
        return false;
    }
    std::int32_t skipped = 0;
    if ((version == 2 || version >= 5) && !take(&skipped, 4))
    {
        return false;
    }
    std::int32_t modelCount = 0;
    std::int32_t frameCount = 1;
    if (!take(&modelCount, 4) || (version >= 5 && !take(&frameCount, 4)) || frameCount < 1 || frameCount > 65536)
    {
        return false;
    }
    if (frames)
    {
        *frames = frameCount;
    }
    std::int32_t vertexCount = 0;
    const std::size_t stride = 12 * 4 + 8 + (version >= 6 ? 8 : 0) + (version >= 1 ? 4 : 0);
    if (!take(&vertexCount, 4) || vertexCount <= 0 || static_cast<std::size_t>(vertexCount) > (size - at) / stride)
    {
        return false;
    }
    std::vector<Vertex> vertices(static_cast<std::size_t>(vertexCount));
    for (Vertex& vertex : vertices)
    {
        float position[3];
        float normal[3];
        float binormal[3];
        float tangent[3];
        float uv[2];
        float uv2[2];
        std::uint8_t colour[4] = {255, 255, 255, 255};
        if (!take(position, 12) || !take(normal, 12) || !take(binormal, 12) || !take(tangent, 12) || !take(uv, 8) ||
            (version >= 6 && !take(uv2, 8)) || (version >= 1 && !take(colour, 4)))
        {
            return false;
        }
        vertex.position = {position[0], position[1], position[2]};
        vertex.normal = {normal[0], normal[1], normal[2]};
        vertex.tangent = {tangent[0], tangent[1], tangent[2]};
        vertex.texCoord = {uv[0], uv[1]};
        const vector3 across = cross(vertex.normal, vertex.tangent);
        vertex.bitangentSign = dot(across, vector3{binormal[0], binormal[1], binormal[2]}) < 0.f ? -1.f : 1.f;
        vertex.color = {colour[0] / 255.f, colour[1] / 255.f, colour[2] / 255.f};
        vertex.alpha = colour[3] / 255.f;
    }
    std::int32_t faceCount = 0;
    if (!take(&faceCount, 4) || faceCount <= 0 || static_cast<std::size_t>(faceCount) > (size - at) / 12)
    {
        return false;
    }
    std::vector<std::uint32_t> indices(static_cast<std::size_t>(faceCount) * 3);
    for (std::uint32_t& index : indices)
    {
        std::int32_t one = 0;
        if (!take(&one, 4) || one < 0 || one >= vertexCount)
        {
            return false;
        }
        index = static_cast<std::uint32_t>(one);
    }
    mesh.setVertices(std::move(vertices));
    mesh.setIndices(std::move(indices));
    return true;
}

EffekseerImportResult importEffekseer(
    const std::filesystem::path& file,
    Scene& scene,
    Node* parent,
    const std::string& name,
    const EffekseerImportOptions& options)
{
    EffekseerImportResult result;
    std::vector<std::uint8_t> bytes;
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec) || !files::read(file, bytes) || bytes.empty())
    {
        result.error = "file_not_found";
        return result;
    }
    Xml document;
    if (bytes.size() >= 24 && std::memcmp(bytes.data(), "EFKE", 4) == 0)
    {
        if (!parseEfkefc(bytes, document))
        {
            result.error = "damaged_file";
            return result;
        }
    }
    else if (!parseXmlText(std::string(bytes.begin(), bytes.end()), document))
    {
        result.error = "not_an_effect";
        return result;
    }
    const Xml* project = document.child("EffekseerProject");
    const Xml* root = project ? project->child("Root") : nullptr;
    if (!root)
    {
        result.error = "not_an_effect";
        return result;
    }
    const Xml* children = root->child("Children");
    bool any = false;
    if (children)
    {
        for (const Xml& one : children->children)
        {
            any = any || one.name == "Node";
        }
    }
    if (!any)
    {
        result.error = "no_nodes";
        return result;
    }
    if (const Xml* version = project->child("ToolVersion"))
    {
        result.toolVersion = version->text;
    }
    result.root = scene.createEmptyNode(parent ? parent : &scene.root(), name.empty() ? pathToUtf8(file.stem()) : name);
    if (!result.root)
    {
        result.error = "damaged_file";
        return result;
    }
    Importer importer{scene, options, file.parent_path(), result, {}, {}};
    {
        // "1.62", "1.70e": percent of the life is the default of an F-curve from 1.6 on.
        char* end = nullptr;
        const float tool = std::strtof(result.toolVersion.c_str(), &end);
        importer.percentCurves = end != result.toolVersion.c_str() && tool >= 1.595f;
    }
    if (const Xml* levels = project->child("LOD"))
    {
        // A level counts while the ones before it are on; each starts at its distance.
        const float fallback[3] = {16.f, 32.f, 64.f};
        for (int level = 1; level <= 3; ++level)
        {
            const std::string index = std::to_string(level);
            if (!flag(levels, ("Lod" + index + "Enabled").c_str(), false))
            {
                break;
            }
            importer.lodDistances.push_back(
                std::max(0.f, number(levels, ("Distance" + index).c_str(), fallback[level - 1])) * options.scale);
        }
    }
    for (const Xml& one : children->children)
    {
        if (one.name == "Node")
        {
            importer.build(one, result.root, false, 1.f, 1.f);
        }
    }
    for (const char* part : {"Dynamic"})
    {
        // The editor writes the block of an effect that has none: one with no equation
        // (and no level) says nothing that is lost.
        const Xml* block = project->child(part);
        const Xml* said = block ? (std::string(part) == "Dynamic" ? block->child("Equations") : block) : nullptr;
        if (said && !said->children.empty())
        {
            importer.note("effect", std::string(part) + " settings not imported");
        }
    }
    return result;
}

} // namespace mh
