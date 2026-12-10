#include "InochiImport.h"

#include "PuppetEdit.h"
#include "UiAtlasPack.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <map>
#include <set>

namespace mh::editor
{

namespace
{

using Json = nlohmann::json;

// ---------------------------------------------------------------------------------------
// The file: "TRNSRTS\0", the length of the JSON and the JSON (big endian), then
// "TEX_SECT", how many textures, and each as its length, its encoding (0 PNG, 1 TGA,
// 2 BC7) and its bytes. An "EXT_SECT" after that is left alone.

std::uint32_t bigEndian(const std::vector<std::uint8_t>& bytes, std::size_t at)
{
    return (static_cast<std::uint32_t>(bytes[at]) << 24) | (static_cast<std::uint32_t>(bytes[at + 1]) << 16) |
           (static_cast<std::uint32_t>(bytes[at + 2]) << 8) | static_cast<std::uint32_t>(bytes[at + 3]);
}

struct Encoded
{
    int encoding = 0;
    std::vector<std::uint8_t> bytes;
};

bool readInochiFile(const std::filesystem::path& path, Json& model, std::vector<Encoded>& textures, std::string& error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        error = "the file is not there";
        return false;
    }
    const std::vector<std::uint8_t> bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() < 12 || std::memcmp(bytes.data(), "TRNSRTS\0", 8) != 0)
    {
        error = "not an Inochi2D puppet (.inp or .inx)";
        return false;
    }
    const std::size_t length = bigEndian(bytes, 8);
    if (12 + length > bytes.size())
    {
        error = "the puppet's JSON is cut short";
        return false;
    }
    model = Json::parse(bytes.begin() + 12, bytes.begin() + 12 + static_cast<std::ptrdiff_t>(length), nullptr, false);
    if (model.is_discarded() || !model.is_object() || !model.contains("nodes"))
    {
        error = "the puppet's JSON is not read";
        return false;
    }
    std::size_t at = 12 + length;
    if (at + 12 > bytes.size() || std::memcmp(bytes.data() + at, "TEX_SECT", 8) != 0)
    {
        error = "the puppet has no textures";
        return false;
    }
    at += 8;
    const std::uint32_t count = bigEndian(bytes, at);
    at += 4;
    for (std::uint32_t t = 0; t < count; ++t)
    {
        if (at + 5 > bytes.size())
        {
            error = "the textures are cut short";
            return false;
        }
        const std::size_t size = bigEndian(bytes, at);
        Encoded texture;
        texture.encoding = bytes[at + 4];
        at += 5;
        if (at + size > bytes.size())
        {
            error = "the textures are cut short";
            return false;
        }
        texture.bytes.assign(bytes.begin() + static_cast<std::ptrdiff_t>(at), bytes.begin() + static_cast<std::ptrdiff_t>(at + size));
        at += size;
        textures.push_back(std::move(texture));
    }
    return true;
}

// A TGA: true colour, 24 or 32 bits, raw or RLE. Top row first in out.
bool decodeTga(const std::vector<std::uint8_t>& data, mh::Image& out)
{
    if (data.size() < 18)
    {
        return false;
    }
    const int idLength = data[0];
    const int mapType = data[1];
    const int type = data[2];
    const int mapLength = data[5] | (data[6] << 8);
    const int mapBits = data[7];
    const int width = data[12] | (data[13] << 8);
    const int height = data[14] | (data[15] << 8);
    const int bits = data[16];
    const bool topFirst = (data[17] & 0x20) != 0;
    if ((type != 2 && type != 10) || (bits != 24 && bits != 32) || width <= 0 || height <= 0)
    {
        return false;
    }
    const int stride = bits / 8;
    std::size_t at = 18 + static_cast<std::size_t>(idLength) + (mapType ? static_cast<std::size_t>(mapLength) * ((mapBits + 7) / 8) : 0);
    const std::size_t pixels = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
    std::vector<std::uint8_t> read(pixels * 4, 0);
    const auto pixelAt = [&](std::size_t from, std::size_t to) {
        read[to * 4] = data[from + 2];
        read[to * 4 + 1] = data[from + 1];
        read[to * 4 + 2] = data[from];
        read[to * 4 + 3] = stride == 4 ? data[from + 3] : 255;
    };
    std::size_t done = 0;
    if (type == 2)
    {
        if (at + pixels * static_cast<std::size_t>(stride) > data.size())
        {
            return false;
        }
        for (; done < pixels; ++done, at += static_cast<std::size_t>(stride))
        {
            pixelAt(at, done);
        }
    }
    else
    {
        while (done < pixels)
        {
            if (at >= data.size())
            {
                return false;
            }
            const int header = data[at++];
            const std::size_t run = static_cast<std::size_t>((header & 0x7f) + 1);
            if (header & 0x80)
            {
                if (at + static_cast<std::size_t>(stride) > data.size())
                {
                    return false;
                }
                for (std::size_t k = 0; k < run && done < pixels; ++k)
                {
                    pixelAt(at, done++);
                }
                at += static_cast<std::size_t>(stride);
            }
            else
            {
                if (at + run * static_cast<std::size_t>(stride) > data.size())
                {
                    return false;
                }
                for (std::size_t k = 0; k < run && done < pixels; ++k, at += static_cast<std::size_t>(stride))
                {
                    pixelAt(at, done++);
                }
            }
        }
    }
    out.width = width;
    out.height = height;
    out.pixels.assign(pixels * 4, 0);
    const std::size_t row = static_cast<std::size_t>(width) * 4;
    for (int y = 0; y < height; ++y)
    {
        const int from = topFirst ? y : height - 1 - y;
        std::memcpy(&out.pixels[static_cast<std::size_t>(y) * row], &read[static_cast<std::size_t>(from) * row], row);
    }
    return true;
}

bool decodeTexture(const Encoded& texture, mh::Image& out, std::string& error)
{
    if (texture.encoding == 1)
    {
        if (!decodeTga(texture.bytes, out))
        {
            error = "a TGA texture is not read";
            return false;
        }
        return true;
    }
    if (texture.encoding == 0)
    {
        // A PNG: through the engine's reader, from a file of its own.
        std::error_code ignored;
        const std::filesystem::path temporary =
            std::filesystem::temp_directory_path(ignored) / ("mh_inochi_" + std::to_string(reinterpret_cast<std::uintptr_t>(&texture)) + ".png");
        {
            std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
            file.write(reinterpret_cast<const char*>(texture.bytes.data()), static_cast<std::streamsize>(texture.bytes.size()));
        }
        const bool read = mh::loadImage(temporary, out, mh::ColorSpace::sRGB);
        std::filesystem::remove(temporary, ignored);
        if (!read || out.empty())
        {
            error = "a PNG texture is not read";
            return false;
        }
        return true;
    }
    error = "a texture is compressed (BC7): export the model with PNG or TGA textures";
    return false;
}

// Every clear or faint pixel of an atlas gets the colour of the nearest pixel that shows. The
// smaller copies the GPU draws from far away average colours without their alpha, and
// clear black there would darken every edge (a dark line round a mouth seen from afar).
void fillClearColour(mh::Image& picture)
{
    const std::size_t width = static_cast<std::size_t>(picture.width);
    const std::size_t height = static_cast<std::size_t>(picture.height);
    std::vector<std::uint8_t>& pixels = picture.pixels;
    std::vector<std::uint8_t> known(width * height, 0);
    std::vector<std::size_t> queue;
    queue.reserve(width * height);
    for (std::size_t i = 0; i < known.size(); ++i)
    {
        // A faint pixel's colour is not to be trusted either: kept as Inochi2D keeps it, its
        // colour was a few levels of 255 and comes back near black.
        if (pixels[i * 4 + 3] >= 24)
        {
            known[i] = 1;
            queue.push_back(i);
        }
    }
    // Breadth first from every pixel that shows: each clear one takes its first neighbour's colour.
    for (std::size_t head = 0; head < queue.size(); ++head)
    {
        const std::size_t at = queue[head];
        const std::size_t x = at % width;
        const std::size_t y = at / width;
        const std::size_t around[4] = {x > 0 ? at - 1 : at, x + 1 < width ? at + 1 : at, y > 0 ? at - width : at,
                                       y + 1 < height ? at + width : at};
        for (std::size_t next : around)
        {
            if (known[next])
            {
                continue;
            }
            known[next] = 1;
            pixels[next * 4] = pixels[at * 4];
            pixels[next * 4 + 1] = pixels[at * 4 + 1];
            pixels[next * 4 + 2] = pixels[at * 4 + 2];
            queue.push_back(next);
        }
    }
}

// Inochi2D's textures keep their colours multiplied by their alpha: a soft edge of skin is
// stored dark. A texture whose colours are nowhere brighter than its alpha (and that has
// soft edges) is taken back to plain colours, or every edge would draw a dark line.
void unpremultiply(mh::Image& picture)
{
    std::vector<std::uint8_t>& pixels = picture.pixels;
    std::size_t soft = 0;
    for (std::size_t p = 0; p + 3 < pixels.size(); p += 4)
    {
        const int alpha = pixels[p + 3];
        if (std::max({pixels[p], pixels[p + 1], pixels[p + 2]}) > alpha + 2)
        {
            return;
        }
        soft += alpha > 0 && alpha < 255 ? 1 : 0;
    }
    if (soft == 0)
    {
        return;
    }
    for (std::size_t p = 0; p + 3 < pixels.size(); p += 4)
    {
        const int alpha = pixels[p + 3];
        for (std::size_t c = 0; c < 3; ++c)
        {
            pixels[p + c] = alpha == 0 ? 0 : static_cast<std::uint8_t>(std::min(255, (pixels[p + c] * 255 + alpha / 2) / alpha));
        }
    }
}

// ---------------------------------------------------------------------------------------
// The model: its nodes, as a list where each parent comes before its children.

struct Node
{
    std::string type;
    std::string name;
    std::uint32_t uuid = 0;
    int parent = -1;
    bool enabled = true;
    bool lockToRoot = false;
    float zsort = 0.f;
    float translation[2] = {0.f, 0.f};
    float rotation = 0.f;
    float scale[2] = {1.f, 1.f};
    // A Part: its mesh, in the node's own space.
    std::vector<float> vertices;
    std::vector<float> uvs;
    std::vector<std::uint32_t> indices;
    int texture = -1;
    float opacity = 1.f;
    std::string blend = "Normal";
    float tint[3] = {1.f, 1.f, 1.f};
    std::vector<std::pair<std::uint32_t, std::string>> masks;
    // A SimplePhysics: the parameter it moves.
    std::uint32_t physicsParameter = 0;
    float frequency = 1.f;
    float damping = 0.5f;
};

float numberOf(const Json& json, const char* key, float fallback)
{
    const auto found = json.find(key);
    return found != json.end() && found->is_number() ? found->get<float>() : fallback;
}

void readNodes(const Json& json, int parent, std::vector<Node>& nodes)
{
    if (!json.is_object())
    {
        return;
    }
    Node node;
    node.type = json.value("type", "Node");
    node.name = json.value("name", "");
    node.uuid = json.value("uuid", 0u);
    node.parent = parent;
    node.enabled = json.value("enabled", true);
    node.lockToRoot = json.value("lockToRoot", false);
    node.zsort = numberOf(json, "zsort", 0.f);
    if (const auto transform = json.find("transform"); transform != json.end() && transform->is_object())
    {
        const Json trans = transform->value("trans", Json::array());
        const Json rot = transform->value("rot", Json::array());
        const Json scale = transform->value("scale", Json::array());
        for (int k = 0; k < 2; ++k)
        {
            node.translation[k] = trans.size() > static_cast<std::size_t>(k) && trans[k].is_number() ? trans[k].get<float>() : 0.f;
            node.scale[k] = scale.size() > static_cast<std::size_t>(k) && scale[k].is_number() ? scale[k].get<float>() : 1.f;
        }
        node.rotation = rot.size() > 2 && rot[2].is_number() ? rot[2].get<float>() : 0.f;
    }
    if (node.type == "Part")
    {
        const Json mesh = json.value("mesh", Json::object());
        for (const auto& value : mesh.value("verts", Json::array()))
        {
            node.vertices.push_back(value.is_number() ? value.get<float>() : 0.f);
        }
        for (const auto& value : mesh.value("uvs", Json::array()))
        {
            node.uvs.push_back(value.is_number() ? value.get<float>() : 0.f);
        }
        for (const auto& value : mesh.value("indices", Json::array()))
        {
            node.indices.push_back(value.is_number_unsigned() ? value.get<std::uint32_t>() : 0u);
        }
        const Json textures = json.value("textures", Json::array());
        node.texture = !textures.empty() && textures[0].is_number_unsigned() ? static_cast<int>(textures[0].get<std::uint32_t>()) : -1;
    }
    if (node.type == "Part" || node.type == "Composite")
    {
        node.opacity = numberOf(json, "opacity", 1.f);
        node.blend = json.value("blend_mode", "Normal");
        const Json tint = json.value("tint", Json::array());
        for (int k = 0; k < 3 && static_cast<std::size_t>(k) < tint.size(); ++k)
        {
            node.tint[k] = tint[k].is_number() ? tint[k].get<float>() : 1.f;
        }
        for (const auto& mask : json.value("masks", Json::array()))
        {
            if (mask.is_object())
            {
                node.masks.push_back({mask.value("source", 0u), mask.value("mode", "Mask")});
            }
        }
    }
    if (node.type == "SimplePhysics")
    {
        node.physicsParameter = json.value("param", 0u);
        node.frequency = numberOf(json, "frequency", 1.f);
        node.damping = numberOf(json, "angle_damping", 0.5f);
    }
    const int index = static_cast<int>(nodes.size());
    nodes.push_back(std::move(node));
    for (const auto& child : json.value("children", Json::array()))
    {
        readNodes(child, index, nodes);
    }
}

// What a parameter does to a node: a value at each of its keys, [x][y], one number or,
// for "deform", dx, dy for each vertex.
struct Binding
{
    int node = -1;
    std::string target;
    std::vector<std::vector<std::vector<float>>> values;
};

struct Parameter
{
    std::string name;
    std::uint32_t uuid = 0;
    bool twoAxes = false;
    float minimum[2] = {0.f, 0.f};
    float maximum[2] = {1.f, 1.f};
    float rest[2] = {0.f, 0.f};
    // From 0 to 1, ascending.
    std::vector<float> axis[2];
    std::vector<Binding> bindings;
    // The puppet's parameters it is: one, or two for two axes.
    std::string names[2];
};

bool readParameters(const Json& model, const std::vector<Node>& nodes, std::vector<Parameter>& parameters, std::string& error)
{
    std::map<std::uint32_t, int> byUuid;
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        byUuid[nodes[n].uuid] = static_cast<int>(n);
    }
    for (const auto& entry : model.value("param", Json::array()))
    {
        if (!entry.is_object())
        {
            continue;
        }
        Parameter parameter;
        parameter.name = entry.value("name", "");
        parameter.uuid = entry.value("uuid", 0u);
        parameter.twoAxes = entry.value("is_vec2", false);
        const Json minimum = entry.value("min", Json::array());
        const Json maximum = entry.value("max", Json::array());
        const Json rest = entry.value("defaults", Json::array());
        const Json axes = entry.value("axis_points", Json::array());
        for (int k = 0; k < 2; ++k)
        {
            const std::size_t at = static_cast<std::size_t>(k);
            parameter.minimum[k] = minimum.size() > at && minimum[at].is_number() ? minimum[at].get<float>() : 0.f;
            parameter.maximum[k] = maximum.size() > at && maximum[at].is_number() ? maximum[at].get<float>() : 1.f;
            parameter.rest[k] = rest.size() > at && rest[at].is_number() ? rest[at].get<float>() : 0.f;
            if (axes.size() > at && axes[at].is_array())
            {
                for (const auto& point : axes[at])
                {
                    parameter.axis[k].push_back(point.is_number() ? point.get<float>() : 0.f);
                }
            }
            if (parameter.axis[k].empty())
            {
                parameter.axis[k].push_back(0.f);
            }
        }
        for (const auto& item : entry.value("bindings", Json::array()))
        {
            const auto node = byUuid.find(item.value("node", 0u));
            if (node == byUuid.end())
            {
                continue;
            }
            Binding binding;
            binding.node = node->second;
            binding.target = item.value("param_name", "");
            const Json values = item.value("values", Json::array());
            const std::size_t columns = parameter.axis[0].size();
            const std::size_t rows = parameter.axis[1].size();
            if (values.size() != columns)
            {
                error = "the parameter '" + parameter.name + "' has a binding with the wrong number of values";
                return false;
            }
            binding.values.assign(columns, std::vector<std::vector<float>>(rows));
            for (std::size_t x = 0; x < columns; ++x)
            {
                for (std::size_t y = 0; y < rows && y < values[x].size(); ++y)
                {
                    const Json& value = values[x][y];
                    std::vector<float>& out = binding.values[x][y];
                    if (value.is_number())
                    {
                        out.push_back(value.get<float>());
                    }
                    else if (value.is_array())
                    {
                        for (const auto& pair : value)
                        {
                            if (pair.is_array() && pair.size() >= 2)
                            {
                                out.push_back(pair[0].get<float>());
                                out.push_back(pair[1].get<float>());
                            }
                        }
                    }
                }
            }
            parameter.bindings.push_back(std::move(binding));
        }
        parameters.push_back(std::move(parameter));
    }
    return true;
}

// ---------------------------------------------------------------------------------------
// The model posed for some values, as Inochi2D poses it: each binding gives its node an
// offset (translations and rotations and the z order add up, scales multiply, deforms add
// to the vertices), each node's transform is its own with that offset, after its parent's,
// and a part's vertices go through its transform.

struct Posed
{
    // For each node: its transform (a b c / d e f) and its z order.
    std::vector<std::array<float, 6>> matrix;
    std::vector<float> zsort;
    // For each part: x, y of each vertex, in the model's space.
    std::vector<std::vector<float>> points;
};

void locateAxis(const std::vector<float>& axis, float value, std::size_t& below, float& part)
{
    below = 0;
    part = 0.f;
    if (axis.size() < 2 || value <= axis.front())
    {
        return;
    }
    if (value >= axis.back())
    {
        below = axis.size() - 2;
        part = 1.f;
        return;
    }
    while (below + 2 < axis.size() && value >= axis[below + 1])
    {
        ++below;
    }
    const float span = axis[below + 1] - axis[below];
    part = span > 1.0e-9f ? (value - axis[below]) / span : 0.f;
}

// values: two for each parameter, as the parameter's own numbers (not from 0 to 1).
void poseModel(const std::vector<Node>& nodes, const std::vector<Parameter>& parameters, const std::vector<float>& values, Posed& out)
{
    const std::size_t count = nodes.size();
    std::vector<std::array<float, 2>> moved(count, {0.f, 0.f});
    std::vector<float> turned(count, 0.f);
    std::vector<std::array<float, 2>> scaled(count, {1.f, 1.f});
    std::vector<float> sorted(count, 0.f);
    std::vector<std::vector<float>> deformed(count);
    for (std::size_t n = 0; n < count; ++n)
    {
        deformed[n].assign(nodes[n].vertices.size(), 0.f);
    }
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        const Parameter& parameter = parameters[p];
        std::size_t at[2] = {0, 0};
        float part[2] = {0.f, 0.f};
        for (int k = 0; k < 2; ++k)
        {
            const float span = parameter.maximum[k] - parameter.minimum[k];
            const float unit = std::fabs(span) > 1.0e-9f ? (values[p * 2 + static_cast<std::size_t>(k)] - parameter.minimum[k]) / span : 0.f;
            locateAxis(parameter.axis[k], unit, at[k], part[k]);
        }
        const std::size_t x1 = std::min(at[0] + 1, parameter.axis[0].size() - 1);
        const std::size_t y1 = std::min(at[1] + 1, parameter.axis[1].size() - 1);
        const float weights[4] = {(1.f - part[0]) * (1.f - part[1]), part[0] * (1.f - part[1]), (1.f - part[0]) * part[1], part[0] * part[1]};
        const std::size_t xs[4] = {at[0], x1, at[0], x1};
        const std::size_t ys[4] = {at[1], at[1], y1, y1};
        for (const Binding& binding : parameter.bindings)
        {
            std::vector<float> value;
            for (int c = 0; c < 4; ++c)
            {
                if (weights[c] == 0.f)
                {
                    continue;
                }
                const std::vector<float>& corner = binding.values[xs[c]][ys[c]];
                if (value.size() < corner.size())
                {
                    value.resize(corner.size(), 0.f);
                }
                for (std::size_t i = 0; i < corner.size(); ++i)
                {
                    value[i] += corner[i] * weights[c];
                }
            }
            if (value.empty())
            {
                continue;
            }
            const std::size_t n = static_cast<std::size_t>(binding.node);
            const std::string& target = binding.target;
            if (target == "deform")
            {
                for (std::size_t i = 0; i < value.size() && i < deformed[n].size(); ++i)
                {
                    deformed[n][i] += value[i];
                }
            }
            else if (target == "transform.t.x")
            {
                moved[n][0] += value[0];
            }
            else if (target == "transform.t.y")
            {
                moved[n][1] += value[0];
            }
            else if (target == "transform.r.z")
            {
                turned[n] += value[0];
            }
            else if (target == "transform.s.x")
            {
                scaled[n][0] *= value[0];
            }
            else if (target == "transform.s.y")
            {
                scaled[n][1] *= value[0];
            }
            else if (target == "zSort")
            {
                sorted[n] += value[0];
            }
            // transform.r.x and r.y turn a node in depth, which a flat drawing does not
            // show; opacity and the rest are left as they are.
        }
    }
    out.matrix.assign(count, {1.f, 0.f, 0.f, 0.f, 1.f, 0.f});
    out.zsort.assign(count, 0.f);
    out.points.assign(count, {});
    for (std::size_t n = 0; n < count; ++n)
    {
        const Node& node = nodes[n];
        const float angle = node.rotation + turned[n];
        const float sx = node.scale[0] * scaled[n][0];
        const float sy = node.scale[1] * scaled[n][1];
        const float c = std::cos(angle);
        const float s = std::sin(angle);
        const std::array<float, 6> local = {c * sx, -s * sy, node.translation[0] + moved[n][0], s * sx, c * sy, node.translation[1] + moved[n][1]};
        const int above = node.lockToRoot ? (n == 0 ? -1 : 0) : node.parent;
        if (above >= 0)
        {
            const std::array<float, 6>& p = out.matrix[static_cast<std::size_t>(above)];
            out.matrix[n] = {p[0] * local[0] + p[1] * local[3], p[0] * local[1] + p[1] * local[4], p[0] * local[2] + p[1] * local[5] + p[2],
                             p[3] * local[0] + p[4] * local[3], p[3] * local[1] + p[4] * local[4], p[3] * local[2] + p[4] * local[5] + p[5]};
        }
        else
        {
            out.matrix[n] = local;
        }
        out.zsort[n] = (node.parent >= 0 ? out.zsort[static_cast<std::size_t>(node.parent)] : 0.f) + node.zsort + sorted[n];
        if (node.type == "Part")
        {
            const std::array<float, 6>& m = out.matrix[n];
            std::vector<float>& points = out.points[n];
            points.resize(node.vertices.size());
            for (std::size_t i = 0; i + 1 < node.vertices.size(); i += 2)
            {
                const float x = node.vertices[i] + deformed[n][i];
                const float y = node.vertices[i + 1] + deformed[n][i + 1];
                points[i] = m[0] * x + m[1] * y + m[2];
                points[i + 1] = m[3] * x + m[4] * y + m[5];
            }
        }
    }
}

// The name a puppet's parameter or piece gets: Inochi2D's "Head:: Yaw-Pitch" is
// "Head Yaw-Pitch".
std::string plainName(const std::string& name)
{
    std::string out;
    for (std::size_t i = 0; i < name.size(); ++i)
    {
        if (static_cast<unsigned char>(name[i]) < 32)
        {
            continue;
        }
        if (name[i] == ':' && i + 1 < name.size() && name[i + 1] == ':')
        {
            ++i;
            out += ' ';
            continue;
        }
        out += name[i];
    }
    std::string squeezed;
    for (char c : out)
    {
        if (c == ' ' && (squeezed.empty() || squeezed.back() == ' '))
        {
            continue;
        }
        squeezed += c;
    }
    while (!squeezed.empty() && squeezed.back() == ' ')
    {
        squeezed.pop_back();
    }
    return squeezed.empty() ? std::string("Part") : squeezed;
}

std::string lower(std::string text)
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

double rounded(float value, double step)
{
    return std::round(static_cast<double>(value) / step) * step;
}

Json roundedList(const std::vector<float>& values, double step)
{
    Json out = Json::array();
    for (float value : values)
    {
        out.push_back(rounded(value, step));
    }
    return out;
}

// A region of a picture made smaller by scale (0 to 1], each pixel the average of what it
// covers, weighted by alpha so clear pixels do not darken the edges.
mh::Image shrink(const mh::Image& source, int left, int top, int width, int height, float scale)
{
    mh::Image out;
    out.width = std::max(1, static_cast<int>(std::ceil(static_cast<float>(width) * scale)));
    out.height = std::max(1, static_cast<int>(std::ceil(static_cast<float>(height) * scale)));
    out.pixels.assign(static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4, 0);
    const float step = 1.f / scale;
    for (int y = 0; y < out.height; ++y)
    {
        const int y0 = top + static_cast<int>(std::floor(static_cast<float>(y) * step));
        const int y1 = std::min(top + height, std::max(y0 + 1, top + static_cast<int>(std::floor(static_cast<float>(y + 1) * step))));
        for (int x = 0; x < out.width; ++x)
        {
            const int x0 = left + static_cast<int>(std::floor(static_cast<float>(x) * step));
            const int x1 = std::min(left + width, std::max(x0 + 1, left + static_cast<int>(std::floor(static_cast<float>(x + 1) * step))));
            double sum[4] = {0.0, 0.0, 0.0, 0.0};
            int taken = 0;
            for (int sy = y0; sy < y1; ++sy)
            {
                for (int sx = x0; sx < x1; ++sx)
                {
                    if (sx < 0 || sy < 0 || sx >= source.width || sy >= source.height)
                    {
                        ++taken;
                        continue;
                    }
                    const std::uint8_t* p = &source.pixels[(static_cast<std::size_t>(sy) * static_cast<std::size_t>(source.width) + static_cast<std::size_t>(sx)) * 4];
                    const double a = p[3] / 255.0;
                    sum[0] += p[0] * a;
                    sum[1] += p[1] * a;
                    sum[2] += p[2] * a;
                    sum[3] += a;
                    ++taken;
                }
            }
            std::uint8_t* q = &out.pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(out.width) + static_cast<std::size_t>(x)) * 4];
            if (taken > 0 && sum[3] > 1.0e-6)
            {
                q[0] = static_cast<std::uint8_t>(std::clamp(sum[0] / sum[3], 0.0, 255.0));
                q[1] = static_cast<std::uint8_t>(std::clamp(sum[1] / sum[3], 0.0, 255.0));
                q[2] = static_cast<std::uint8_t>(std::clamp(sum[2] / sum[3], 0.0, 255.0));
                q[3] = static_cast<std::uint8_t>(std::clamp(sum[3] / taken * 255.0 + 0.5, 0.0, 255.0));
            }
        }
    }
    return out;
}

// ---------------------------------------------------------------------------------------
// Masks. Inochi2D cuts a masked part to where its source's texture shows; a puppet cuts a
// piece to a mesh. So a source gets a mesh of its own that follows the outline of what
// its texture shows: the outline traced, made simpler and cut in triangles.

struct Point
{
    float x = 0.f;
    float y = 0.f;
};

// The outer outline of each blob of solid pixels of at least `smallest` pixels (Moore
// neighbour tracing), through the pixels' centres.
std::vector<std::vector<Point>> traceOutlines(const std::vector<std::uint8_t>& solid, int width, int height, int smallest)
{
    std::vector<std::vector<Point>> outlines;
    std::vector<int> label(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    const auto cell = [&](int x, int y) { return static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x); };
    const auto at = [&](int x, int y) { return x >= 0 && y >= 0 && x < width && y < height && solid[cell(x, y)] != 0; };
    int next = 0;
    std::vector<std::size_t> stack;
    for (int y = 0; y < height; ++y)
    {
        for (int x = 0; x < width; ++x)
        {
            const std::size_t start = cell(x, y);
            if (!solid[start] || label[start])
            {
                continue;
            }
            // The blob, by flood fill. (x, y) is its first pixel in reading order, so the
            // pixel to its west is outside it.
            ++next;
            int size = 0;
            stack.assign(1, start);
            label[start] = next;
            while (!stack.empty())
            {
                const std::size_t index = stack.back();
                stack.pop_back();
                ++size;
                const int px = static_cast<int>(index % static_cast<std::size_t>(width));
                const int py = static_cast<int>(index / static_cast<std::size_t>(width));
                const int around[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (const auto& step : around)
                {
                    const int nx = px + step[0];
                    const int ny = py + step[1];
                    if (at(nx, ny) && !label[cell(nx, ny)])
                    {
                        label[cell(nx, ny)] = next;
                        stack.push_back(cell(nx, ny));
                    }
                }
            }
            if (size < smallest)
            {
                continue;
            }
            // Moore neighbour tracing, clockwise on the screen, from the west.
            static const int ring[8][2] = {{-1, 0}, {-1, -1}, {0, -1}, {1, -1}, {1, 0}, {1, 1}, {0, 1}, {-1, 1}};
            const auto mine = [&](int cx, int cy) { return at(cx, cy) && label[cell(cx, cy)] == next; };
            std::vector<Point> outline;
            int cx = x;
            int cy = y;
            int from = 0;
            const std::size_t limit = static_cast<std::size_t>(size) * 4 + 16;
            do
            {
                outline.push_back({static_cast<float>(cx) + 0.5f, static_cast<float>(cy) + 0.5f});
                int found = -1;
                for (int k = 0; k < 8; ++k)
                {
                    const int d = (from + k) % 8;
                    if (mine(cx + ring[d][0], cy + ring[d][1]))
                    {
                        found = d;
                        break;
                    }
                }
                if (found < 0)
                {
                    break;
                }
                cx += ring[found][0];
                cy += ring[found][1];
                // The next search starts beside the pixel it came from.
                from = (found + 6) % 8;
            } while ((cx != x || cy != y) && outline.size() < limit);
            if (outline.size() >= 3)
            {
                outlines.push_back(std::move(outline));
            }
        }
    }
    return outlines;
}

float distanceToSegment(const Point& p, const Point& a, const Point& b)
{
    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float length = dx * dx + dy * dy;
    const float t = length > 0.f ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.f, 1.f) : 0.f;
    const float ex = a.x + dx * t - p.x;
    const float ey = a.y + dy * t - p.y;
    return std::sqrt(ex * ex + ey * ey);
}

void simplifyRun(const std::vector<Point>& points, std::size_t first, std::size_t last, float tolerance, std::vector<bool>& keep)
{
    float worst = 0.f;
    std::size_t at = first;
    for (std::size_t i = first + 1; i < last; ++i)
    {
        const float d = distanceToSegment(points[i], points[first], points[last]);
        if (d > worst)
        {
            worst = d;
            at = i;
        }
    }
    if (worst > tolerance)
    {
        keep[at] = true;
        simplifyRun(points, first, at, tolerance, keep);
        simplifyRun(points, at, last, tolerance, keep);
    }
}

// Douglas-Peucker on a closed outline, split at its point farthest from the first.
std::vector<Point> simplifyOutline(const std::vector<Point>& points, float tolerance)
{
    if (points.size() < 4)
    {
        return points;
    }
    std::size_t far = 0;
    float most = -1.f;
    for (std::size_t i = 1; i < points.size(); ++i)
    {
        const float dx = points[i].x - points[0].x;
        const float dy = points[i].y - points[0].y;
        if (dx * dx + dy * dy > most)
        {
            most = dx * dx + dy * dy;
            far = i;
        }
    }
    std::vector<Point> closed = points;
    closed.push_back(points[0]);
    std::vector<bool> keep(closed.size(), false);
    keep[0] = keep[far] = keep[closed.size() - 1] = true;
    simplifyRun(closed, 0, far, tolerance, keep);
    simplifyRun(closed, far, closed.size() - 1, tolerance, keep);
    std::vector<Point> out;
    for (std::size_t i = 0; i + 1 < closed.size(); ++i)
    {
        if (keep[i])
        {
            out.push_back(closed[i]);
        }
    }
    return out;
}

// Ear clipping: triangles as indices into polygon. One that cannot be cut whole gives the
// triangles it could.
std::vector<std::uint32_t> triangulate(const std::vector<Point>& polygon)
{
    std::vector<std::uint32_t> out;
    const std::size_t n = polygon.size();
    if (n < 3)
    {
        return out;
    }
    double area = 0.0;
    for (std::size_t i = 0; i < n; ++i)
    {
        const Point& a = polygon[i];
        const Point& b = polygon[(i + 1) % n];
        area += static_cast<double>(a.x) * b.y - static_cast<double>(b.x) * a.y;
    }
    // Ears are turns of one sign: go round the way that makes them positive.
    std::vector<std::uint32_t> left(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        left[i] = static_cast<std::uint32_t>(area > 0.0 ? i : n - 1 - i);
    }
    const auto cross = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        return (polygon[b].x - polygon[a].x) * (polygon[c].y - polygon[a].y) - (polygon[b].y - polygon[a].y) * (polygon[c].x - polygon[a].x);
    };
    const auto inside = [&](std::uint32_t p, std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        return cross(a, b, p) >= 0.f && cross(b, c, p) >= 0.f && cross(c, a, p) >= 0.f;
    };
    std::size_t misses = 0;
    std::size_t i = 0;
    while (left.size() > 3 && misses < left.size() * 2)
    {
        const std::size_t count = left.size();
        const std::uint32_t a = left[(i + count - 1) % count];
        const std::uint32_t b = left[i % count];
        const std::uint32_t c = left[(i + 1) % count];
        bool ear = cross(a, b, c) > 0.f;
        for (std::size_t k = 0; ear && k < count; ++k)
        {
            const std::uint32_t p = left[k];
            if (p != a && p != b && p != c && inside(p, a, b, c))
            {
                ear = false;
            }
        }
        if (ear)
        {
            out.insert(out.end(), {a, b, c});
            left.erase(left.begin() + static_cast<std::ptrdiff_t>(i % count));
            misses = 0;
            i = i % left.size();
        }
        else
        {
            ++misses;
            i = (i + 1) % count;
        }
    }
    if (left.size() == 3 && cross(left[0], left[1], left[2]) > 0.f)
    {
        out.insert(out.end(), {left[0], left[1], left[2]});
    }
    return out;
}

// Where a point is in a mesh, by the mesh's uvs: the triangle it is in (or the nearest)
// and its weights there.
void weighIn(const std::vector<float>& uvs, const std::vector<std::uint32_t>& indices, float u, float v, std::uint32_t corners[3], float weights[3])
{
    float best = 1.0e30f;
    for (std::size_t t = 0; t + 2 < indices.size(); t += 3)
    {
        const std::uint32_t i0 = indices[t];
        const std::uint32_t i1 = indices[t + 1];
        const std::uint32_t i2 = indices[t + 2];
        const float ax = uvs[i0 * 2];
        const float ay = uvs[i0 * 2 + 1];
        const float bx = uvs[i1 * 2];
        const float by = uvs[i1 * 2 + 1];
        const float cx = uvs[i2 * 2];
        const float cy = uvs[i2 * 2 + 1];
        const float d = (by - cy) * (ax - cx) + (cx - bx) * (ay - cy);
        if (std::fabs(d) < 1.0e-12f)
        {
            continue;
        }
        float w0 = ((by - cy) * (u - cx) + (cx - bx) * (v - cy)) / d;
        float w1 = ((cy - ay) * (u - cx) + (ax - cx) * (v - cy)) / d;
        float w2 = 1.f - w0 - w1;
        const float outside = std::max({0.f, -w0, -w1, -w2});
        if (outside >= best)
        {
            continue;
        }
        best = outside;
        if (outside > 0.f)
        {
            w0 = std::max(w0, 0.f);
            w1 = std::max(w1, 0.f);
            w2 = std::max(w2, 0.f);
            const float sum = w0 + w1 + w2;
            w0 /= sum;
            w1 /= sum;
            w2 /= sum;
        }
        corners[0] = i0;
        corners[1] = i1;
        corners[2] = i2;
        weights[0] = w0;
        weights[1] = w1;
        weights[2] = w2;
        if (outside == 0.f)
        {
            return;
        }
    }
}

} // namespace

bool isInochiPuppetFile(const std::filesystem::path& path)
{
    const std::string extension = lower(path.extension().string());
    return extension == ".inp" || extension == ".inx";
}

PuppetImportResult importPuppetFromInochi(
    const std::filesystem::path& file, const std::filesystem::path& projectDir, const std::string& name, float pixelsPerUnit)
{
    PuppetImportResult result;
    Json model;
    std::vector<Encoded> encoded;
    if (!readInochiFile(file, model, encoded, result.error))
    {
        return result;
    }
    std::vector<Node> nodes;
    readNodes(model["nodes"], -1, nodes);
    std::vector<Parameter> parameters;
    if (!readParameters(model, nodes, parameters, result.error))
    {
        return result;
    }

    // The puppet's parameters: each of the model's, with two axes as two.
    std::set<std::string> taken;
    const auto unique = [&](std::string wanted) {
        std::string made = wanted;
        for (int k = 2; taken.count(made); ++k)
        {
            made = wanted + " " + std::to_string(k);
        }
        taken.insert(made);
        return made;
    };
    Json puppetParameters = Json::array();
    for (Parameter& parameter : parameters)
    {
        const std::string base = plainName(parameter.name);
        for (int k = 0; k < (parameter.twoAxes ? 2 : 1); ++k)
        {
            parameter.names[k] = unique(parameter.twoAxes ? base + (k == 0 ? " X" : " Y") : base);
            const float low = std::min(parameter.minimum[k], parameter.maximum[k]);
            const float high = std::max(parameter.minimum[k], parameter.maximum[k]);
            puppetParameters.push_back(
                {{"name", parameter.names[k]}, {"min", low}, {"max", high}, {"rest", std::clamp(parameter.rest[k], low, high)}});
        }
    }

    // The parts that are drawn: enabled, under enabled nodes, with a mesh and a texture.
    std::vector<bool> on(nodes.size(), true);
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        on[n] = nodes[n].enabled && (nodes[n].parent < 0 || on[static_cast<std::size_t>(nodes[n].parent)]);
    }
    // The composite each part is drawn in, -1 for none: the nearest above it.
    std::vector<int> composite(nodes.size(), -1);
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        for (int at = nodes[n].parent; at >= 0; at = nodes[static_cast<std::size_t>(at)].parent)
        {
            if (nodes[static_cast<std::size_t>(at)].type == "Composite")
            {
                composite[n] = at;
                break;
            }
        }
    }
    std::vector<int> parts;
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        const Node& node = nodes[n];
        if (node.type == "Part" && on[n] && node.vertices.size() >= 6 && node.uvs.size() == node.vertices.size() &&
            node.indices.size() >= 3 && node.texture >= 0 && node.texture < static_cast<int>(encoded.size()))
        {
            parts.push_back(static_cast<int>(n));
        }
    }
    if (parts.empty())
    {
        result.error = "the model has no part to draw";
        return result;
    }

    // At rest, and the order the model draws its parts in: the higher z order behind, and
    // the parts of a composite together, in its place, in their own order.
    std::vector<float> restValues(parameters.size() * 2);
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        restValues[p * 2] = parameters[p].rest[0];
        restValues[p * 2 + 1] = parameters[p].rest[1];
    }
    const auto orderOf = [&](const Posed& posed, int n) {
        const int group = composite[static_cast<std::size_t>(n)];
        if (group < 0)
        {
            return -posed.zsort[static_cast<std::size_t>(n)];
        }
        const float own = posed.zsort[static_cast<std::size_t>(n)] - posed.zsort[static_cast<std::size_t>(group)];
        return -posed.zsort[static_cast<std::size_t>(group)] - own * 1.0e-3f;
    };
    Posed rest;
    poseModel(nodes, parameters, restValues, rest);
    std::stable_sort(parts.begin(), parts.end(), [&](int a, int b) { return orderOf(rest, a) < orderOf(rest, b); });

    // The canvas: around the drawing at rest, with room for it to move.
    float bounds[4] = {1.0e30f, 1.0e30f, -1.0e30f, -1.0e30f};
    for (int n : parts)
    {
        const std::vector<float>& points = rest.points[static_cast<std::size_t>(n)];
        for (std::size_t i = 0; i + 1 < points.size(); i += 2)
        {
            bounds[0] = std::min(bounds[0], points[i]);
            bounds[1] = std::min(bounds[1], points[i + 1]);
            bounds[2] = std::max(bounds[2], points[i]);
            bounds[3] = std::max(bounds[3], points[i + 1]);
        }
    }
    const float tall = bounds[3] - bounds[1];
    const float margin = std::ceil(tall * 0.05f);
    const float shift[2] = {margin - bounds[0], margin - bounds[1]};
    const float canvasWidth = std::ceil(bounds[2] - bounds[0] + margin * 2.f);
    const float canvasHeight = std::ceil(tall + margin * 2.f);
    result.width = static_cast<int>(canvasWidth);
    result.height = static_cast<int>(canvasHeight);

    // The textures: each part's region of its own, packed into one atlas.
    std::map<int, mh::Image> pictures;
    for (int n : parts)
    {
        const int texture = nodes[static_cast<std::size_t>(n)].texture;
        if (pictures.count(texture))
        {
            continue;
        }
        mh::Image picture;
        if (!decodeTexture(encoded[static_cast<std::size_t>(texture)], picture, result.error))
        {
            return result;
        }
        unpremultiply(picture);
        pictures[texture] = std::move(picture);
    }
    struct Region
    {
        int left = 0;
        int top = 0;
        int width = 0;
        int height = 0;
    };
    std::vector<Region> regions(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        const Node& node = nodes[static_cast<std::size_t>(parts[i])];
        const mh::Image& picture = pictures[node.texture];
        float uv[4] = {1.f, 1.f, 0.f, 0.f};
        for (std::size_t k = 0; k + 1 < node.uvs.size(); k += 2)
        {
            uv[0] = std::min(uv[0], node.uvs[k]);
            uv[1] = std::min(uv[1], node.uvs[k + 1]);
            uv[2] = std::max(uv[2], node.uvs[k]);
            uv[3] = std::max(uv[3], node.uvs[k + 1]);
        }
        // A mesh may reach past its picture (uvs under 0 or over 1): there it shows nothing,
        // so the region takes those clear pixels in too, and no neighbour's in the atlas.
        const auto across = [](float value, int size, float extra) {
            return std::clamp(value, -0.25f, 1.25f) * static_cast<float>(size) + extra;
        };
        const int left = static_cast<int>(std::floor(across(uv[0], picture.width, -2.f)));
        const int top = static_cast<int>(std::floor(across(uv[1], picture.height, -2.f)));
        const int right = std::max(left + 1, static_cast<int>(std::ceil(across(uv[2], picture.width, 2.f))));
        const int bottom = std::max(top + 1, static_cast<int>(std::ceil(across(uv[3], picture.height, 2.f))));
        regions[i] = {left, top, right - left, bottom - top};
    }
    constexpr int kAtlas = 4096;
    constexpr int kPadding = 4;
    std::vector<std::size_t> tallestFirst(parts.size());
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        tallestFirst[i] = i;
    }
    std::stable_sort(tallestFirst.begin(), tallestFirst.end(), [&](std::size_t a, std::size_t b) { return regions[a].height > regions[b].height; });
    float scale = 1.f;
    std::vector<PackRect> placed;
    for (;; scale *= 0.94f)
    {
        if (scale < 0.05f)
        {
            result.error = "the textures do not fit an atlas of 4096";
            return result;
        }
        std::vector<PackRect> sizes;
        for (std::size_t i : tallestFirst)
        {
            sizes.push_back({0, 0, std::max(1, static_cast<int>(std::ceil(static_cast<float>(regions[i].width) * scale))),
                             std::max(1, static_cast<int>(std::ceil(static_cast<float>(regions[i].height) * scale)))});
        }
        if (shelfPack(kAtlas, kAtlas, kPadding, sizes, placed))
        {
            break;
        }
    }
    std::vector<PackRect> where(parts.size());
    for (std::size_t k = 0; k < tallestFirst.size(); ++k)
    {
        where[tallestFirst[k]] = placed[k];
    }
    mh::Image sheet = makeBlankRgbaImage(kAtlas, kAtlas);
    // What each part's picture shows in the atlas, for its masks.
    std::vector<std::vector<std::uint8_t>> alphas(parts.size());
    std::vector<std::array<int, 2>> cutSizes(parts.size(), {0, 0});
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        const Node& node = nodes[static_cast<std::size_t>(parts[i])];
        mh::Image cut = shrink(pictures[node.texture], regions[i].left, regions[i].top, regions[i].width, regions[i].height, scale);
        // The part's tint, in its pixels.
        if (node.tint[0] != 1.f || node.tint[1] != 1.f || node.tint[2] != 1.f)
        {
            for (std::size_t p = 0; p + 3 < cut.pixels.size(); p += 4)
            {
                for (int c = 0; c < 3; ++c)
                {
                    cut.pixels[p + static_cast<std::size_t>(c)] =
                        static_cast<std::uint8_t>(std::clamp(static_cast<float>(cut.pixels[p + static_cast<std::size_t>(c)]) * node.tint[c], 0.f, 255.f));
                }
            }
        }
        alphas[i].assign(cut.pixels.size() / 4, 0);
        for (std::size_t p = 0; p < alphas[i].size(); ++p)
        {
            alphas[i][p] = cut.pixels[p * 4 + 3];
        }
        cutSizes[i] = {cut.width, cut.height};
        bleedLayerColour(cut.pixels, cut.width, cut.height);
        blitImageRect(sheet, where[i].x, where[i].y, cut, 0, 0, std::min(cut.width, where[i].w), std::min(cut.height, where[i].h));
    }
    result.atlasSize = kAtlas;

    // The pieces, in the order they are drawn.
    std::map<int, std::string> pieceName;
    std::set<std::string> pieceNames;
    for (int n : parts)
    {
        std::string wanted = plainName(nodes[static_cast<std::size_t>(n)].name);
        std::string made = wanted;
        for (int k = 2; pieceNames.count(made); ++k)
        {
            made = wanted + " " + std::to_string(k);
        }
        pieceNames.insert(made);
        pieceName[n] = made;
    }
    std::map<std::uint32_t, int> byUuid;
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        byUuid[nodes[n].uuid] = static_cast<int>(n);
    }
    // Which parameters reach a node: those bound to it or to a node above it.
    std::vector<std::set<std::size_t>> reaching(nodes.size());
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        for (const Binding& binding : parameters[p].bindings)
        {
            reaching[static_cast<std::size_t>(binding.node)].insert(p);
        }
    }
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        const int above = nodes[n].parent;
        if (above >= 0)
        {
            reaching[n].insert(reaching[static_cast<std::size_t>(above)].begin(), reaching[static_cast<std::size_t>(above)].end());
        }
    }

    // Each parameter at each of its keys, the others at rest.
    struct Keyed
    {
        std::vector<Posed> forms;
    };
    std::vector<Keyed> keyed(parameters.size());
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        const Parameter& parameter = parameters[p];
        const std::size_t columns = parameter.axis[0].size();
        const std::size_t rows = parameter.twoAxes ? parameter.axis[1].size() : 1;
        for (std::size_t y = 0; y < rows; ++y)
        {
            for (std::size_t x = 0; x < columns; ++x)
            {
                std::vector<float> values = restValues;
                values[p * 2] = parameter.minimum[0] + parameter.axis[0][x] * (parameter.maximum[0] - parameter.minimum[0]);
                if (parameter.twoAxes)
                {
                    values[p * 2 + 1] = parameter.minimum[1] + parameter.axis[1][y] * (parameter.maximum[1] - parameter.minimum[1]);
                }
                Posed posed;
                poseModel(nodes, parameters, values, posed);
                keyed[p].forms.push_back(std::move(posed));
            }
        }
    }

    Json pieces = Json::array();
    std::vector<std::size_t> partOfPiece;
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        const int n = parts[i];
        const Node& node = nodes[static_cast<std::size_t>(n)];
        const std::vector<float>& restPoints = rest.points[static_cast<std::size_t>(n)];
        std::vector<float> vertices(restPoints.size());
        for (std::size_t k = 0; k + 1 < restPoints.size(); k += 2)
        {
            vertices[k] = restPoints[k] + shift[0];
            vertices[k + 1] = restPoints[k + 1] + shift[1];
        }
        const mh::Image& picture = pictures[node.texture];
        std::vector<float> uvs(node.uvs.size());
        for (std::size_t k = 0; k + 1 < node.uvs.size(); k += 2)
        {
            const float px = node.uvs[k] * static_cast<float>(picture.width) - static_cast<float>(regions[i].left);
            const float py = node.uvs[k + 1] * static_cast<float>(picture.height) - static_cast<float>(regions[i].top);
            uvs[k] = (static_cast<float>(where[i].x) + px * scale) / static_cast<float>(kAtlas);
            uvs[k + 1] = (static_cast<float>(where[i].y) + py * scale) / static_cast<float>(kAtlas);
        }
        std::vector<float> uvsKept = uvs;
        Json indices = Json::array();
        const std::uint32_t vertexCount = static_cast<std::uint32_t>(vertices.size() / 2);
        for (std::size_t k = 0; k + 2 < node.indices.size(); k += 3)
        {
            if (node.indices[k] < vertexCount && node.indices[k + 1] < vertexCount && node.indices[k + 2] < vertexCount)
            {
                indices.push_back(node.indices[k]);
                indices.push_back(node.indices[k + 1]);
                indices.push_back(node.indices[k + 2]);
            }
        }
        const float restOrder = orderOf(rest, n);
        float opacity = node.opacity;
        bool multiply = lower(node.blend) == "multiply";
        const int group = composite[static_cast<std::size_t>(n)];
        if (group >= 0)
        {
            opacity *= nodes[static_cast<std::size_t>(group)].opacity;
            multiply = multiply || lower(nodes[static_cast<std::size_t>(group)].blend) == "multiply";
        }
        Json piece = {{"name", pieceName[n]},
                      {"vertices", roundedList(vertices, 0.01)},
                      {"uvs", roundedList(uvsKept, 1.0e-6)},
                      {"indices", indices},
                      {"opacity", std::clamp(opacity, 0.f, 1.f)},
                      {"order", rounded(restOrder, 1.0e-5)}};
        if (multiply)
        {
            piece["blend"] = "multiply";
        }
        // Masks: the part shows only over the meshes of its sources. One that shows where its
        // source is not (a dodge mask) has no match and is left whole.
        Json clips = Json::array();
        for (const auto& [source, mode] : node.masks)
        {
            const auto found = byUuid.find(source);
            if (lower(mode) == "mask" && found != byUuid.end() && pieceName.count(found->second) && found->second != n)
            {
                clips.push_back(pieceName[found->second]);
            }
        }
        if (lower(node.blend) == "cliptolower")
        {
            // Over what is under it: in a composite, its other parts drawn before it that are
            // not clipped themselves; else the part it hangs from.
            for (std::size_t j = 0; j < i; ++j)
            {
                const int other = parts[j];
                if (group >= 0 && composite[static_cast<std::size_t>(other)] == group && lower(nodes[static_cast<std::size_t>(other)].blend) != "cliptolower")
                {
                    clips.push_back(pieceName[other]);
                }
            }
            if (clips.empty() && node.parent >= 0 && pieceName.count(node.parent))
            {
                clips.push_back(pieceName[node.parent]);
            }
        }
        if (!clips.empty())
        {
            piece["clip"] = clips;
        }
        // A layer for each parameter that reaches it: how far it is from rest at each key.
        Json layers = Json::array();
        for (std::size_t p : reaching[static_cast<std::size_t>(n)])
        {
            const Parameter& parameter = parameters[p];
            Json forms = Json::array();
            bool moves = false;
            for (const Posed& posed : keyed[p].forms)
            {
                const std::vector<float>& points = posed.points[static_cast<std::size_t>(n)];
                std::vector<float> offsets(points.size());
                float most = 0.f;
                for (std::size_t k = 0; k < points.size(); ++k)
                {
                    offsets[k] = points[k] - restPoints[k];
                    most = std::max(most, std::fabs(offsets[k]));
                }
                const float order = orderOf(posed, n) - restOrder;
                Json form = Json::object();
                if (most >= 0.01f)
                {
                    form["offsets"] = roundedList(offsets, 0.01);
                    moves = true;
                }
                if (std::fabs(order) > 1.0e-6f)
                {
                    form["order"] = rounded(order, 1.0e-5);
                    moves = true;
                }
                forms.push_back(form);
            }
            if (!moves)
            {
                continue;
            }
            Json names = Json::array();
            Json points = Json::array();
            for (int k = 0; k < (parameter.twoAxes ? 2 : 1); ++k)
            {
                names.push_back(parameter.names[k]);
                std::vector<float> values;
                for (float unit : parameter.axis[k])
                {
                    values.push_back(parameter.minimum[k] + unit * (parameter.maximum[k] - parameter.minimum[k]));
                }
                if (parameter.maximum[k] < parameter.minimum[k])
                {
                    // Keys go up: a parameter from a high value to a low one is read backwards.
                    std::reverse(values.begin(), values.end());
                }
                points.push_back(values);
            }
            if (parameter.maximum[0] < parameter.minimum[0] || (parameter.twoAxes && parameter.maximum[1] < parameter.minimum[1]))
            {
                // Rare, and the forms would need turning too: left out.
                continue;
            }
            layers.push_back({{"keys", {{"parameters", names}, {"points", points}}}, {"forms", forms}});
        }
        if (!layers.empty())
        {
            piece["layers"] = layers;
        }
        partOfPiece.push_back(i);
        pieces.push_back(piece);
        result.pieces.push_back({pieceName[n], static_cast<int>(where[i].x), static_cast<int>(where[i].y), where[i].w, where[i].h,
                                 static_cast<int>(indices.size() / 3)});
    }

    // Each piece a mask cuts to gets an outline of what its texture shows: a piece that is
    // not drawn, whose vertices hang inside the source's mesh and move as it does.
    std::map<std::string, std::string> outlineOf;
    const std::size_t drawnPieces = pieces.size();
    for (std::size_t k = 0; k < drawnPieces; ++k)
    {
        if (!pieces[k].contains("clip"))
        {
            continue;
        }
        Json clips = Json::array();
        for (const auto& clipName : pieces[k]["clip"])
        {
            const std::string source = clipName.get<std::string>();
            if (!outlineOf.count(source))
            {
                outlineOf[source] = "";
                std::size_t s = 0;
                while (s < drawnPieces && pieces[s]["name"].get<std::string>() != source)
                {
                    ++s;
                }
                if (s >= drawnPieces)
                {
                    clips.push_back(source);
                    continue;
                }
                const std::size_t i = partOfPiece[s];
                const int w = cutSizes[i][0];
                const int h = cutSizes[i][1];
                std::vector<std::uint8_t> solid(alphas[i].size(), 0);
                for (std::size_t p = 0; p < solid.size(); ++p)
                {
                    solid[p] = alphas[i][p] >= 128 ? 1 : 0;
                }
                std::vector<Point> outlinePoints;
                std::vector<std::uint32_t> outlineIndices;
                for (const std::vector<Point>& traced : traceOutlines(solid, w, h, 24))
                {
                    std::vector<Point> simple = simplifyOutline(traced, 1.5f);
                    for (float tolerance = 2.5f; simple.size() > 160; tolerance *= 1.6f)
                    {
                        simple = simplifyOutline(traced, tolerance);
                    }
                    const std::vector<std::uint32_t> made = triangulate(simple);
                    const std::uint32_t base = static_cast<std::uint32_t>(outlinePoints.size());
                    outlinePoints.insert(outlinePoints.end(), simple.begin(), simple.end());
                    for (std::uint32_t index : made)
                    {
                        outlineIndices.push_back(base + index);
                    }
                }
                if (outlineIndices.size() >= 3)
                {
                    const Json& from = pieces[s];
                    std::vector<float> sourceUvs;
                    std::vector<float> sourceVertices;
                    std::vector<std::uint32_t> sourceIndices;
                    for (const auto& value : from["uvs"])
                    {
                        sourceUvs.push_back(value.get<float>() * static_cast<float>(kAtlas));
                    }
                    for (const auto& value : from["vertices"])
                    {
                        sourceVertices.push_back(value.get<float>());
                    }
                    for (const auto& value : from["indices"])
                    {
                        sourceIndices.push_back(value.get<std::uint32_t>());
                    }
                    std::vector<std::array<std::uint32_t, 3>> corners(outlinePoints.size());
                    std::vector<std::array<float, 3>> weights(outlinePoints.size());
                    std::vector<float> vertices;
                    std::vector<float> uvs;
                    for (std::size_t p = 0; p < outlinePoints.size(); ++p)
                    {
                        const float u = static_cast<float>(where[i].x) + outlinePoints[p].x;
                        const float v = static_cast<float>(where[i].y) + outlinePoints[p].y;
                        corners[p] = {0, 0, 0};
                        weights[p] = {1.f, 0.f, 0.f};
                        weighIn(sourceUvs, sourceIndices, u, v, corners[p].data(), weights[p].data());
                        float x = 0.f;
                        float y = 0.f;
                        for (std::size_t c = 0; c < 3; ++c)
                        {
                            x += sourceVertices[corners[p][c] * 2] * weights[p][c];
                            y += sourceVertices[corners[p][c] * 2 + 1] * weights[p][c];
                        }
                        vertices.push_back(x);
                        vertices.push_back(y);
                        uvs.push_back(u / static_cast<float>(kAtlas));
                        uvs.push_back(v / static_cast<float>(kAtlas));
                    }
                    Json indices = Json::array();
                    for (std::uint32_t index : outlineIndices)
                    {
                        indices.push_back(index);
                    }
                    std::string outlineName = source + " Mask";
                    for (int copy = 2; pieceNames.count(outlineName); ++copy)
                    {
                        outlineName = source + " Mask " + std::to_string(copy);
                    }
                    pieceNames.insert(outlineName);
                    Json outline = {{"name", outlineName},
                                    {"vertices", roundedList(vertices, 0.01)},
                                    {"uvs", roundedList(uvs, 1.0e-6)},
                                    {"indices", indices},
                                    {"opacity", 0.f},
                                    {"order", from.value("order", 0.0)}};
                    // Its layers are the source's: each vertex moves as the points it hangs
                    // between.
                    if (from.contains("layers"))
                    {
                        Json layers = Json::array();
                        for (const auto& layer : from["layers"])
                        {
                            Json forms = Json::array();
                            for (const auto& form : layer["forms"])
                            {
                                Json made = Json::object();
                                if (form.contains("offsets"))
                                {
                                    std::vector<float> offsets(outlinePoints.size() * 2, 0.f);
                                    const Json& given = form["offsets"];
                                    for (std::size_t p = 0; p < outlinePoints.size(); ++p)
                                    {
                                        for (std::size_t c = 0; c < 3; ++c)
                                        {
                                            const std::size_t corner = corners[p][c];
                                            offsets[p * 2] += given[corner * 2].get<float>() * weights[p][c];
                                            offsets[p * 2 + 1] += given[corner * 2 + 1].get<float>() * weights[p][c];
                                        }
                                    }
                                    made["offsets"] = roundedList(offsets, 0.01);
                                }
                                forms.push_back(made);
                            }
                            layers.push_back({{"keys", layer["keys"]}, {"forms", forms}});
                        }
                        outline["layers"] = layers;
                    }
                    pieces.push_back(outline);
                    outlineOf[source] = outlineName;
                }
            }
            clips.push_back(outlineOf[source].empty() ? source : outlineOf[source]);
        }
        pieces[k]["clip"] = clips;
    }

    // Life: blinking, breathing, the look, and the model's physics as springs.
    Json life = Json::object();
    Json blink = Json::array();
    std::string breath;
    Json gaze = Json::array();
    for (const Parameter& parameter : parameters)
    {
        const std::string named = lower(parameter.name);
        if (named.find("blink") != std::string::npos && !parameter.twoAxes)
        {
            // Open at rest: closed is the other end.
            const float closed = std::fabs(parameter.rest[0] - parameter.minimum[0]) < std::fabs(parameter.rest[0] - parameter.maximum[0])
                                     ? parameter.maximum[0]
                                     : parameter.minimum[0];
            blink.push_back({{"parameter", parameter.names[0]}, {"closed", closed}});
        }
        if (named.find("breath") != std::string::npos && breath.empty() && !parameter.twoAxes)
        {
            breath = parameter.names[0];
        }
        if (named.find("eye") != std::string::npos && named.find("move") != std::string::npos && !parameter.twoAxes)
        {
            gaze.push_back({{"parameter", parameter.names[0]}, {"axis", "x"}, {"amount", parameter.maximum[0]}});
        }
        if (named.find("head") != std::string::npos && named.find("yaw") != std::string::npos && parameter.twoAxes)
        {
            gaze.push_back({{"parameter", parameter.names[0]}, {"axis", "x"}, {"amount", parameter.maximum[0] * 0.5f}});
            gaze.push_back({{"parameter", parameter.names[1]}, {"axis", "y"}, {"amount", parameter.maximum[1] * 0.5f}});
        }
    }
    if (!blink.empty())
    {
        life["blink"] = {{"targets", blink}, {"interval", 3.5f}};
    }
    if (!breath.empty())
    {
        life["breath"] = {{"parameter", breath}, {"amount", 1.f}, {"period", 3.5f}};
    }
    if (!gaze.empty())
    {
        life["gaze"] = {{"targets", gaze}};
    }
    Json springs = Json::array();
    std::map<std::uint32_t, std::size_t> parameterByUuid;
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        parameterByUuid[parameters[p].uuid] = p;
    }
    std::set<std::size_t> physicsOutputs;
    for (const Node& node : nodes)
    {
        if (node.type == "SimplePhysics" && parameterByUuid.count(node.physicsParameter))
        {
            physicsOutputs.insert(parameterByUuid[node.physicsParameter]);
        }
    }
    for (std::size_t n = 0; n < nodes.size(); ++n)
    {
        const Node& node = nodes[n];
        if (node.type != "SimplePhysics" || !on[n] || !parameterByUuid.count(node.physicsParameter))
        {
            continue;
        }
        const Parameter& output = parameters[parameterByUuid[node.physicsParameter]];
        // It swings when what carries it turns or moves sideways: the yaw, roll and move
        // parameters that reach its node.
        Json inputs = Json::array();
        for (std::size_t p : reaching[n])
        {
            const std::string named = lower(parameters[p].name);
            if (physicsOutputs.count(p) || named.find("blink") != std::string::npos || named.find("mouth") != std::string::npos)
            {
                continue;
            }
            if (named.find("yaw") != std::string::npos || named.find("roll") != std::string::npos || named.find("move") != std::string::npos)
            {
                inputs.push_back({{"parameter", parameters[p].names[0]}, {"weight", 1.f}});
            }
        }
        springs.push_back({{"output", output.names[0]},
                           {"inputs", inputs},
                           {"scale", 1.f},
                           {"frequency", std::clamp(node.frequency, 0.3f, 4.f)},
                           {"damping", std::clamp(node.damping, 0.05f, 0.9f)},
                           {"move", 0.5f}});
    }
    if (!springs.empty())
    {
        life["springs"] = springs;
    }

    const std::filesystem::path contentDir = projectDir / "Content";
    std::error_code made;
    std::filesystem::create_directories(contentDir, made);
    const std::filesystem::path atlasPath = contentDir / (name + "_atlas.png");
    const std::filesystem::path puppetPath = contentDir / (name + ".mhpuppet");
    fillClearColour(sheet);
    if (!mh::saveImage(atlasPath, sheet))
    {
        result.error = "could not write the atlas";
        return result;
    }
    result.textureFile = "Content/" + name + "_atlas.png";
    result.puppetFile = "Content/" + name + ".mhpuppet";
    Json puppet;
    puppet["version"] = 1;
    puppet["width"] = canvasWidth;
    puppet["height"] = canvasHeight;
    puppet["origin"] = {rounded((bounds[0] + bounds[2]) * 0.5f + shift[0], 0.01), rounded(bounds[3] + shift[1], 0.01)};
    puppet["pixelsPerUnit"] = pixelsPerUnit > 0.f ? pixelsPerUnit : rounded(tall / 1.6f, 0.01);
    puppet["texture"] = result.textureFile;
    puppet["parameters"] = puppetParameters;
    puppet["deformers"] = Json::array();
    puppet["pieces"] = pieces;
    if (!life.empty())
    {
        puppet["life"] = life;
    }
    const Json meta = model.value("meta", Json::object());
    Json credit = Json::object();
    for (const char* key : {"artist", "rigger", "copyright", "licenseURL", "contact"})
    {
        if (meta.contains(key) && meta[key].is_string())
        {
            credit[key] = meta[key];
        }
    }
    if (!credit.empty())
    {
        puppet["credit"] = credit;
    }
    savePuppetFile(puppetPath, puppet, result.error);
    return result;
}

} // namespace mh::editor
