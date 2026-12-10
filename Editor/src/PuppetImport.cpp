#include "PuppetImport.h"

#include "PuppetEdit.h"
#include "UiAtlasPack.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/PuppetAsset.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <set>

namespace mh::editor
{

namespace
{

struct Reader
{
    const std::vector<std::uint8_t>& data;
    std::size_t at = 0;
    bool ok = true;

    bool has(std::size_t bytes) const { return at + bytes <= data.size(); }
    std::uint32_t u8()
    {
        if (!has(1))
        {
            ok = false;
            return 0;
        }
        return data[at++];
    }
    std::uint32_t u16()
    {
        const std::uint32_t high = u8();
        return (high << 8) | u8();
    }
    std::uint32_t u32()
    {
        const std::uint32_t high = u16();
        return (high << 16) | u16();
    }
    std::int32_t i32() { return static_cast<std::int32_t>(u32()); }
    void skip(std::size_t bytes)
    {
        if (!has(bytes))
        {
            ok = false;
            at = data.size();
            return;
        }
        at += bytes;
    }
};

void appendUtf8(std::string& out, std::uint32_t code)
{
    if (code < 0x80)
    {
        out.push_back(static_cast<char>(code));
    }
    else if (code < 0x800)
    {
        out.push_back(static_cast<char>(0xC0 | (code >> 6)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
    else if (code < 0x10000)
    {
        out.push_back(static_cast<char>(0xE0 | (code >> 12)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
    else
    {
        out.push_back(static_cast<char>(0xF0 | (code >> 18)));
        out.push_back(static_cast<char>(0x80 | ((code >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
    }
}

struct ChannelInfo
{
    int id = 0;
    std::uint32_t bytes = 0;
};

// One channel of a layer into a plane of width * height bytes. bytes is what the file
// says the channel takes, its two bytes of compression included.
bool readChannel(Reader& reader, std::uint32_t bytes, int width, int height, std::vector<std::uint8_t>& plane)
{
    const std::size_t end = reader.at + bytes;
    if (bytes < 2 || end > reader.data.size())
    {
        return false;
    }
    const std::uint32_t compression = reader.u16();
    plane.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    if (compression == 0)
    {
        if (reader.at + plane.size() > end)
        {
            return false;
        }
        std::copy(reader.data.begin() + static_cast<std::ptrdiff_t>(reader.at),
            reader.data.begin() + static_cast<std::ptrdiff_t>(reader.at + plane.size()), plane.begin());
    }
    else if (compression == 1)
    {
        // PackBits, a row at a time; the rows' lengths come first.
        std::size_t cursor = reader.at + static_cast<std::size_t>(height) * 2;
        if (cursor > end)
        {
            return false;
        }
        for (int row = 0; row < height; ++row)
        {
            std::uint8_t* out = plane.data() + static_cast<std::size_t>(row) * static_cast<std::size_t>(width);
            int filled = 0;
            const std::size_t rowBytes =
                (static_cast<std::size_t>(reader.data[reader.at + static_cast<std::size_t>(row) * 2]) << 8) |
                reader.data[reader.at + static_cast<std::size_t>(row) * 2 + 1];
            const std::size_t rowEnd = cursor + rowBytes;
            if (rowEnd > end)
            {
                return false;
            }
            while (cursor < rowEnd && filled < width)
            {
                const int control = static_cast<std::int8_t>(reader.data[cursor++]);
                if (control >= 0)
                {
                    const int count = control + 1;
                    for (int i = 0; i < count && cursor < rowEnd && filled < width; ++i)
                    {
                        out[filled++] = reader.data[cursor++];
                    }
                }
                else if (control != -128 && cursor < rowEnd)
                {
                    const int count = 1 - control;
                    const std::uint8_t value = reader.data[cursor++];
                    for (int i = 0; i < count && filled < width; ++i)
                    {
                        out[filled++] = value;
                    }
                }
            }
            cursor = rowEnd;
        }
    }
    else
    {
        return false;
    }
    reader.at = end;
    return true;
}

// The colour of the pixels that show spreads into the clear ones beside them, so the edge
// of a piece does not take the white the file keeps under what is clear.
void bleedColour(std::vector<std::uint8_t>& rgba, int width, int height)
{
    std::vector<std::uint8_t> known(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    for (std::size_t i = 0; i < known.size(); ++i)
    {
        known[i] = rgba[i * 4 + 3] > 0 ? 1 : 0;
    }
    for (int pass = 0; pass < 3; ++pass)
    {
        std::vector<std::uint8_t> next = known;
        for (int y = 0; y < height; ++y)
        {
            for (int x = 0; x < width; ++x)
            {
                const std::size_t at = static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x);
                if (known[at])
                {
                    continue;
                }
                int sum[3] = {0, 0, 0};
                int count = 0;
                const int around[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& step : around)
                {
                    const int nx = x + step[0];
                    const int ny = y + step[1];
                    if (nx < 0 || ny < 0 || nx >= width || ny >= height)
                    {
                        continue;
                    }
                    const std::size_t other = static_cast<std::size_t>(ny) * static_cast<std::size_t>(width) + static_cast<std::size_t>(nx);
                    if (known[other])
                    {
                        sum[0] += rgba[other * 4];
                        sum[1] += rgba[other * 4 + 1];
                        sum[2] += rgba[other * 4 + 2];
                        ++count;
                    }
                }
                if (count > 0)
                {
                    rgba[at * 4] = static_cast<std::uint8_t>(sum[0] / count);
                    rgba[at * 4 + 1] = static_cast<std::uint8_t>(sum[1] / count);
                    rgba[at * 4 + 2] = static_cast<std::uint8_t>(sum[2] / count);
                    next[at] = 1;
                }
            }
        }
        known.swap(next);
    }
}

} // namespace

bool readPsdLayers(
    const std::filesystem::path& path, int& width, int& height, std::vector<PsdLayer>& layers, std::string& error)
{
    layers.clear();
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
    {
        error = "the file is not there";
        return false;
    }
    std::vector<std::uint8_t> data(static_cast<std::size_t>(in.tellg()));
    in.seekg(0);
    in.read(reinterpret_cast<char*>(data.data()), static_cast<std::streamsize>(data.size()));
    Reader reader{data};
    if (data.size() < 26 || data[0] != '8' || data[1] != 'B' || data[2] != 'P' || data[3] != 'S')
    {
        error = "not a Photoshop file";
        return false;
    }
    reader.at = 4;
    const std::uint32_t version = reader.u16();
    reader.skip(6);
    reader.u16();
    height = static_cast<int>(reader.u32());
    width = static_cast<int>(reader.u32());
    const std::uint32_t depth = reader.u16();
    const std::uint32_t mode = reader.u16();
    if (version != 1 || depth != 8 || mode != 3)
    {
        error = "only 8-bit RGB .psd files are read (not .psb, 16 bits or CMYK)";
        return false;
    }
    reader.skip(reader.u32());
    reader.skip(reader.u32());
    const std::uint32_t layerAndMask = reader.u32();
    const std::uint32_t layerInfo = reader.u32();
    if (!reader.ok || layerAndMask == 0 || layerInfo == 0)
    {
        error = "the file has no layers";
        return false;
    }
    int count = static_cast<std::int16_t>(reader.u16());
    count = count < 0 ? -count : count;
    std::vector<std::vector<ChannelInfo>> channels(static_cast<std::size_t>(count));
    layers.resize(static_cast<std::size_t>(count));
    for (int i = 0; i < count && reader.ok; ++i)
    {
        PsdLayer& layer = layers[static_cast<std::size_t>(i)];
        const int top = reader.i32();
        const int left = reader.i32();
        const int bottom = reader.i32();
        const int right = reader.i32();
        layer.left = left;
        layer.top = top;
        layer.width = std::max(0, right - left);
        layer.height = std::max(0, bottom - top);
        const std::uint32_t channelCount = reader.u16();
        for (std::uint32_t c = 0; c < channelCount; ++c)
        {
            ChannelInfo info;
            info.id = static_cast<std::int16_t>(reader.u16());
            info.bytes = reader.u32();
            channels[static_cast<std::size_t>(i)].push_back(info);
        }
        reader.skip(8);
        layer.opacity = static_cast<int>(reader.u8());
        reader.u8();
        const std::uint32_t flags = reader.u8();
        layer.visible = (flags & 2u) == 0;
        reader.u8();
        const std::uint32_t extra = reader.u32();
        const std::size_t end = reader.at + extra;
        reader.skip(reader.u32());
        reader.skip(reader.u32());
        const std::uint32_t nameBytes = reader.u8();
        if (reader.has(nameBytes))
        {
            layer.name.assign(reinterpret_cast<const char*>(data.data() + reader.at), nameBytes);
        }
        reader.at += ((static_cast<std::size_t>(nameBytes) + 4) & ~static_cast<std::size_t>(3)) - 1;
        // The blocks after the name: the name in Unicode and whether a folder opens or closes.
        while (reader.ok && reader.at + 12 <= end && end <= data.size())
        {
            reader.skip(4);
            const std::string key(reinterpret_cast<const char*>(data.data() + reader.at), 4);
            reader.skip(4);
            const std::uint32_t bytes = reader.u32();
            const std::size_t next = reader.at + ((static_cast<std::size_t>(bytes) + 1) & ~static_cast<std::size_t>(1));
            if (key == "lsct" && bytes >= 4)
            {
                const std::uint32_t kind = reader.u32();
                layer.group = kind == 1 || kind == 2;
                layer.groupEnd = kind == 3;
            }
            else if (key == "luni" && bytes >= 4)
            {
                const std::uint32_t units = reader.u32();
                std::string name;
                for (std::uint32_t u = 0; u < units && reader.has(2); ++u)
                {
                    std::uint32_t code = reader.u16();
                    if (code >= 0xD800 && code < 0xDC00 && u + 1 < units && reader.has(2))
                    {
                        const std::uint32_t low = reader.u16();
                        ++u;
                        code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
                    }
                    if (code != 0)
                    {
                        appendUtf8(name, code);
                    }
                }
                if (!name.empty())
                {
                    layer.name = name;
                }
            }
            reader.at = next;
        }
        if (end > data.size())
        {
            reader.ok = false;
        }
        reader.at = end;
    }
    // The pictures follow, a layer at a time, a channel at a time.
    for (int i = 0; i < count && reader.ok; ++i)
    {
        PsdLayer& layer = layers[static_cast<std::size_t>(i)];
        const bool drawn = layer.width > 0 && layer.height > 0 && !layer.group && !layer.groupEnd;
        if (drawn)
        {
            layer.rgba.assign(static_cast<std::size_t>(layer.width) * static_cast<std::size_t>(layer.height) * 4, 255);
        }
        for (const ChannelInfo& info : channels[static_cast<std::size_t>(i)])
        {
            const int slot = info.id == -1 ? 3 : info.id;
            if (!drawn || slot < 0 || slot > 3)
            {
                reader.skip(info.bytes);
                continue;
            }
            std::vector<std::uint8_t> plane;
            if (!readChannel(reader, info.bytes, layer.width, layer.height, plane))
            {
                error = "a layer's picture is packed in a way that is not read";
                return false;
            }
            for (std::size_t p = 0; p < plane.size(); ++p)
            {
                layer.rgba[p * 4 + static_cast<std::size_t>(slot)] = plane[p];
            }
        }
    }
    if (!reader.ok)
    {
        error = "the file ends before its layers do";
        return false;
    }
    return true;
}

void bleedLayerColour(std::vector<std::uint8_t>& rgba, int width, int height)
{
    bleedColour(rgba, width, height);
}

namespace
{

PuppetImportResult fromLayers(
    std::vector<PuppetLayer>& layers, int width, int height, const std::filesystem::path& projectDir, const std::string& name,
    float pixelsPerUnit, bool keepRig)
{
    PuppetImportResult result;
    result.width = width;
    result.height = height;
    PuppetLayersResult made = makePuppetFromLayers(layers, width, height, projectDir, name, pixelsPerUnit, keepRig);
    result.merged = made.merged;
    result.kept = made.merge.kept;
    result.remeshed = made.merge.remeshed;
    result.added = made.merge.added;
    result.dropped = made.merge.dropped;
    result.error = made.error;
    result.puppetFile = made.puppetFile;
    result.textureFile = made.textureFile;
    result.atlasSize = made.atlasSize;
    for (const nlohmann::json& piece : made.pieces)
    {
        const auto& rect = piece["rect"];
        result.pieces.push_back(
            {piece.value("name", ""), rect[0].get<int>(), rect[1].get<int>(), rect[2].get<int>(), rect[3].get<int>(),
             piece.value("triangles", 0)});
    }
    return result;
}

} // namespace

PuppetImportResult importPuppetFromPsd(
    const std::filesystem::path& psd, const std::filesystem::path& projectDir, const std::string& name, float pixelsPerUnit, bool keepRig)
{
    PuppetImportResult result;
    std::vector<PsdLayer> read;
    if (!readPsdLayers(psd, result.width, result.height, read, result.error))
    {
        return result;
    }
    // The layers that become pieces: those that show and have a picture.
    std::vector<PuppetLayer> layers;
    for (PsdLayer& layer : read)
    {
        if (!layer.visible || layer.rgba.empty() || layer.opacity == 0)
        {
            continue;
        }
        PuppetLayer made;
        made.name = layer.name;
        made.left = layer.left;
        made.top = layer.top;
        made.width = layer.width;
        made.height = layer.height;
        made.opacity = static_cast<float>(layer.opacity) / 255.f;
        made.rgba = std::move(layer.rgba);
        layers.push_back(std::move(made));
    }
    if (layers.empty())
    {
        result.error = "the file has no visible layer with a picture";
        return result;
    }
    return fromLayers(layers, result.width, result.height, projectDir, name, pixelsPerUnit, keepRig);
}

PuppetImportResult importPuppetFromFolder(
    const std::filesystem::path& folder, const std::filesystem::path& projectDir, const std::string& name, float pixelsPerUnit, bool keepRig)
{
    PuppetImportResult result;
    std::vector<PuppetLayer> layers;
    if (!readPictureFolderLayers(folder, result.width, result.height, layers, result.error))
    {
        return result;
    }
    return fromLayers(layers, result.width, result.height, projectDir, name, pixelsPerUnit, keepRig);
}

} // namespace mh::editor
