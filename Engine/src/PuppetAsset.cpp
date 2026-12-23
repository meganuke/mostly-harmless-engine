#include "MostlyHarmless/PuppetAsset.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>
#include <mutex>
#include <sstream>
#include <unordered_map>

namespace mh
{

namespace
{

// The forms a set of keys blends for some values, and how much of each: one with no
// keys, two along one parameter, four across two.
struct Blend
{
    int form[4] = {0, 0, 0, 0};
    float weight[4] = {1.f, 0.f, 0.f, 0.f};
    int count = 1;
};

// Where a value falls among ascending keys: the key below it and how far to the next.
void locate(const std::vector<float>& points, float value, int& below, float& part)
{
    below = 0;
    part = 0.f;
    const int count = static_cast<int>(points.size());
    if (count < 2 || value <= points[0])
    {
        return;
    }
    if (value >= points[static_cast<std::size_t>(count - 1)])
    {
        below = count - 1;
        return;
    }
    while (below + 2 < count && value >= points[static_cast<std::size_t>(below + 1)])
    {
        ++below;
    }
    const float span = points[static_cast<std::size_t>(below + 1)] - points[static_cast<std::size_t>(below)];
    part = span > 1.0e-9f ? (value - points[static_cast<std::size_t>(below)]) / span : 0.f;
}

Blend blendFor(const PuppetKeys& keys, const std::vector<float>& values)
{
    Blend blend;
    if (keys.parameters.empty())
    {
        return blend;
    }
    const auto valueOf = [&](std::size_t axis) {
        const int parameter = keys.parameters[axis];
        return parameter >= 0 && parameter < static_cast<int>(values.size()) ? values[static_cast<std::size_t>(parameter)] : 0.f;
    };
    int i = 0;
    float s = 0.f;
    locate(keys.points[0], valueOf(0), i, s);
    const int n = static_cast<int>(keys.points[0].size());
    const int i1 = std::min(i + 1, n - 1);
    if (keys.parameters.size() == 1)
    {
        blend.count = 2;
        blend.form[0] = i;
        blend.form[1] = i1;
        blend.weight[0] = 1.f - s;
        blend.weight[1] = s;
        return blend;
    }
    int j = 0;
    float t = 0.f;
    locate(keys.points[1], valueOf(1), j, t);
    const int j1 = std::min(j + 1, static_cast<int>(keys.points[1].size()) - 1);
    blend.count = 4;
    blend.form[0] = i + n * j;
    blend.form[1] = i1 + n * j;
    blend.form[2] = i + n * j1;
    blend.form[3] = i1 + n * j1;
    blend.weight[0] = (1.f - s) * (1.f - t);
    blend.weight[1] = s * (1.f - t);
    blend.weight[2] = (1.f - s) * t;
    blend.weight[3] = s * t;
    return blend;
}

// A deformer as it is for some values.
struct Posed
{
    float pivot[2] = {0.f, 0.f};
    float cosine = 1.f;
    float sine = 0.f;
    float scale = 1.f;
    std::vector<float> points;
};

void deform(const PuppetDeformer& deformer, const Posed& posed, float& x, float& y)
{
    if (deformer.kind == PuppetDeformerKind::Rotation)
    {
        const float dx = (x - deformer.pivot[0]) * posed.scale;
        const float dy = (y - deformer.pivot[1]) * posed.scale;
        x = posed.pivot[0] + dx * posed.cosine - dy * posed.sine;
        y = posed.pivot[1] + dx * posed.sine + dy * posed.cosine;
        return;
    }
    // Warp: where the point is in the rectangle at rest, and that place in the bent grid.
    // A point outside goes on along the cell at the edge.
    const float u = (x - deformer.bounds[0]) / deformer.bounds[2] * static_cast<float>(deformer.columns);
    const float v = (y - deformer.bounds[1]) / deformer.bounds[3] * static_cast<float>(deformer.rows);
    const int cx = std::clamp(static_cast<int>(std::floor(u)), 0, deformer.columns - 1);
    const int cy = std::clamp(static_cast<int>(std::floor(v)), 0, deformer.rows - 1);
    const float fx = u - static_cast<float>(cx);
    const float fy = v - static_cast<float>(cy);
    const int stride = deformer.columns + 1;
    const float* a = &posed.points[static_cast<std::size_t>(cy * stride + cx) * 2];
    const float* b = a + 2;
    const float* c = &posed.points[static_cast<std::size_t>((cy + 1) * stride + cx) * 2];
    const float* d = c + 2;
    x = (a[0] * (1.f - fx) + b[0] * fx) * (1.f - fy) + (c[0] * (1.f - fx) + d[0] * fx) * fy;
    y = (a[1] * (1.f - fx) + b[1] * fx) * (1.f - fy) + (c[1] * (1.f - fx) + d[1] * fx) * fy;
}

// A corner of a triangle being cut: where it is, where in the atlas, how opaque.
struct Corner
{
    float x = 0.f;
    float y = 0.f;
    float u = 0.f;
    float v = 0.f;
};

// What of a polygon is on the inner side of the edge from a to b (the side c is on).
// A triangle cut by three edges has six corners at most: room for that and some.
constexpr int kMostCorners = 12;

// What of a polygon (count corners in from) is on the inner side of the edge from a to b,
// into out. Returns how many corners that is.
int cutByEdge(const Corner* from, int count, Corner* out, const float a[2], const float b[2], float side)
{
    int kept = 0;
    const auto distance = [&](const Corner& p) { return ((b[0] - a[0]) * (p.y - a[1]) - (b[1] - a[1]) * (p.x - a[0])) * side; };
    for (int i = 0; i < count && kept + 2 <= kMostCorners; ++i)
    {
        const Corner& here = from[i];
        const Corner& next = from[(i + 1) % count];
        const float dh = distance(here);
        const float dn = distance(next);
        if (dh >= 0.f)
        {
            out[kept++] = here;
        }
        if ((dh >= 0.f) != (dn >= 0.f))
        {
            const float t = dh / (dh - dn);
            out[kept++] = {here.x + (next.x - here.x) * t, here.y + (next.y - here.y) * t, here.u + (next.u - here.u) * t,
                           here.v + (next.v - here.v) * t};
        }
    }
    return kept;
}

bool readKeys(const nlohmann::json& json, const std::vector<ExpressionParameter>& parameters, PuppetKeys& keys, std::size_t& forms, std::string& error)
{
    keys = {};
    forms = 1;
    const auto found = json.find("keys");
    if (found == json.end() || !found->is_object())
    {
        return true;
    }
    const auto names = found->find("parameters");
    const auto points = found->find("points");
    if (names == found->end() || !names->is_array() || points == found->end() || !points->is_array() ||
        names->size() != points->size() || names->size() > 2)
    {
        error = "keys need one or two parameters and their points";
        return false;
    }
    for (std::size_t axis = 0; axis < names->size(); ++axis)
    {
        const std::string name = (*names)[axis].is_string() ? (*names)[axis].get<std::string>() : std::string();
        int index = -1;
        for (std::size_t p = 0; p < parameters.size(); ++p)
        {
            index = parameters[p].name == name ? static_cast<int>(p) : index;
        }
        if (index < 0)
        {
            error = "keys name the parameter '" + name + "', which the puppet does not have";
            return false;
        }
        std::vector<float> values;
        if ((*points)[axis].is_array())
        {
            for (const auto& value : (*points)[axis])
            {
                if (value.is_number())
                {
                    values.push_back(value.get<float>());
                }
            }
        }
        if (values.empty() || !std::is_sorted(values.begin(), values.end()))
        {
            error = "the points of '" + name + "' must be numbers in ascending order";
            return false;
        }
        forms *= values.size();
        keys.parameters.push_back(index);
        keys.points.push_back(std::move(values));
    }
    return true;
}

bool readFloats(const nlohmann::json& json, const char* key, std::vector<float>& out)
{
    out.clear();
    const auto found = json.find(key);
    if (found == json.end() || !found->is_array())
    {
        return false;
    }
    for (const auto& value : *found)
    {
        if (!value.is_number())
        {
            return false;
        }
        out.push_back(value.get<float>());
    }
    return true;
}

// Reads a piece that is a shape: how it is drawn (shape) and the points of its outline
// (the piece's vertices).
bool readShape(const nlohmann::json& json, const nlohmann::json& entry, PuppetPiece& piece, std::vector<float>& points, std::string& error)
{
    PuppetShape& shape = piece.shape;
    const auto flag = [&](const char* key, bool fallback) {
        const auto found = json.find(key);
        return found != json.end() && found->is_boolean() ? found->get<bool>() : fallback;
    };
    const auto number = [&](const char* key, float fallback) {
        const auto found = json.find(key);
        return found != json.end() && found->is_number() ? found->get<float>() : fallback;
    };
    shape.closed = flag("closed", true);
    shape.fill = shape.closed && flag("fill", true);
    shape.line = std::max(number("line", 0.f), 0.f);
    shape.steps = std::clamp(static_cast<int>(number("steps", 8.f)), 1, 32);
    shape.feather = std::clamp(number("feather", 1.f), 0.f, 64.f);
    std::vector<float> numbers;
    for (const char* key : {"color", "lineColor"})
    {
        if (json.contains(key))
        {
            if (!readFloats(json, key, numbers) || (numbers.size() != 3 && numbers.size() != 4))
            {
                error = "the shape '" + piece.name + "' has a " + key + " that is not [r, g, b] or [r, g, b, a]";
                return false;
            }
            float* color = std::string(key) == "color" ? shape.color : shape.lineColor;
            color[3] = 1.f;
            std::copy(numbers.begin(), numbers.end(), color);
        }
    }
    if (const auto taper = json.find("taper"); taper != json.end())
    {
        if (taper->is_number())
        {
            shape.taper[0] = shape.taper[1] = taper->get<float>();
        }
        else if (readFloats(json, "taper", numbers) && numbers.size() == 2)
        {
            shape.taper[0] = numbers[0];
            shape.taper[1] = numbers[1];
        }
        else
        {
            error = "the shape '" + piece.name + "' has a taper that is not a number or two";
            return false;
        }
        shape.taper[0] = std::clamp(shape.taper[0], 0.f, 1.f);
        shape.taper[1] = std::clamp(shape.taper[1], 0.f, 1.f);
        // The two ends cannot thin over more than the whole line.
        const float both = shape.taper[0] + shape.taper[1];
        if (both > 1.f)
        {
            shape.taper[0] /= both;
            shape.taper[1] /= both;
        }
    }
    if (!readFloats(entry, "vertices", points) || points.size() % 2 != 0 || points.size() < (shape.closed ? 6u : 4u))
    {
        error = "the shape '" + piece.name + "' needs the points of its outline: three or more closed, two or more open";
        return false;
    }
    const std::size_t count = points.size() / 2;
    shape.sharp.assign(count, 0);
    if (const auto sharp = json.find("sharp"); sharp != json.end() && sharp->is_array())
    {
        for (const auto& index : *sharp)
        {
            if (!index.is_number_unsigned() || index.get<std::size_t>() >= count)
            {
                error = "the shape '" + piece.name + "' has a sharp point that is not one of its points";
                return false;
            }
            shape.sharp[index.get<std::size_t>()] = 1;
        }
    }
    if (!shape.fill && !(shape.line > 0.f))
    {
        error = "the shape '" + piece.name + "' draws nothing: it needs a fill or a line";
        return false;
    }
    return true;
}

std::mutex g_sharedMutex;
std::unordered_map<std::string, std::shared_ptr<const PuppetAsset>> g_shared;

} // namespace

std::shared_ptr<const PuppetAsset> PuppetAsset::shared(const std::filesystem::path& path)
{
    const std::filesystem::path resolved = resolveResourcePath(path);
    const std::string key = resolved.generic_string();
    {
        std::lock_guard<std::mutex> lock(g_sharedMutex);
        const auto found = g_shared.find(key);
        if (found != g_shared.end())
        {
            return found->second;
        }
    }
    mh::files::Stream in(resolved);
    std::shared_ptr<const PuppetAsset> made;
    if (in)
    {
        std::stringstream text;
        text << in.rdbuf();
        auto asset = std::make_shared<PuppetAsset>();
        std::string error;
        if (asset->parse(text.str(), error))
        {
            made = asset;
        }
        else
        {
            logError("Puppet %s: %s", key.c_str(), error.c_str());
        }
    }
    else
    {
        logError("Puppet %s: the file is not there", key.c_str());
    }
    // A file that cannot be read is remembered too, so it is not tried every frame.
    std::lock_guard<std::mutex> lock(g_sharedMutex);
    g_shared[key] = made;
    return made;
}

void PuppetAsset::forget(const std::filesystem::path& path)
{
    std::lock_guard<std::mutex> lock(g_sharedMutex);
    if (path.empty())
    {
        g_shared.clear();
        return;
    }
    g_shared.erase(resolveResourcePath(path).generic_string());
}

bool PuppetAsset::parse(const std::string& text, std::string& error)
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
    {
        error = "not JSON";
        return false;
    }
    m_width = json.value("width", 0.f);
    m_height = json.value("height", 0.f);
    if (!(m_width > 0.f) || !(m_height > 0.f))
    {
        error = "width and height must be over 0";
        return false;
    }
    m_origin[0] = m_width * 0.5f;
    m_origin[1] = m_height;
    std::vector<float> pair;
    if (readFloats(json, "origin", pair) && pair.size() == 2)
    {
        m_origin[0] = pair[0];
        m_origin[1] = pair[1];
    }
    m_pixelsPerUnit = std::max(json.value("pixelsPerUnit", 100.f), 1.0e-3f);
    m_texture = json.value("texture", "");
    // A puppet with no atlas is drawn with a white picture: any point of it does.
    m_plain[0] = m_plain[1] = 0.5f;
    const bool hasPlain = readFloats(json, "plain", pair) && pair.size() == 2;
    if (hasPlain)
    {
        m_plain[0] = pair[0];
        m_plain[1] = pair[1];
    }
    m_shapes = false;

    m_parameters.clear();
    const auto parameters = json.find("parameters");
    if (parameters != json.end() && parameters->is_array())
    {
        for (const auto& entry : *parameters)
        {
            ExpressionParameter parameter;
            parameter.name = entry.is_object() ? entry.value("name", "") : std::string();
            if (parameter.name.empty())
            {
                error = "a parameter has no name";
                return false;
            }
            parameter.minimum = entry.value("min", 0.f);
            parameter.maximum = entry.value("max", 1.f);
            parameter.rest = std::clamp(entry.value("rest", 0.f), parameter.minimum, parameter.maximum);
            parameter.base = parameter.rest;
            m_parameters.push_back(parameter);
        }
    }

    m_expressions.clear();
    const auto expressions = json.find("expressions");
    if (expressions != json.end() && expressions->is_array())
    {
        for (const auto& item : *expressions)
        {
            Expression expression;
            expression.name = item.is_object() ? item.value("name", "") : std::string();
            const auto entries = item.is_object() ? item.find("entries") : item.end();
            if (expression.name.empty() || entries == item.end() || !entries->is_array())
            {
                continue;
            }
            for (const auto& entry : *entries)
            {
                ExpressionEntry made;
                made.parameter = entry.is_object() ? entry.value("parameter", "") : std::string();
                made.value = entry.is_object() ? entry.value("value", 0.f) : 0.f;
                const std::string mode = entry.is_object() ? entry.value("mode", "set") : std::string("set");
                made.mode = mode == "add" ? ExpressionMode::Add : (mode == "multiply" ? ExpressionMode::Multiply : ExpressionMode::Set);
                if (!made.parameter.empty())
                {
                    expression.entries.push_back(made);
                }
            }
            m_expressions.push_back(std::move(expression));
        }
    }

    m_life.clear();
    if (const auto life = json.find("life"); life != json.end())
    {
        // Tried on a rig, so a file with a life that is not one is refused whole.
        ExpressionRig trial;
        std::string lifeError;
        if (!trial.setLifeJson(life->dump(), lifeError))
        {
            error = "life: " + lifeError;
            return false;
        }
        m_life = life->dump();
    }

    // Deformers: a parent is named, and must come before what hangs from it.
    m_deformers.clear();
    const auto deformerIndex = [&](const std::string& name) {
        for (std::size_t i = 0; i < m_deformers.size(); ++i)
        {
            if (m_deformers[i].name == name)
            {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const auto deformers = json.find("deformers");
    if (deformers != json.end() && deformers->is_array())
    {
        for (const auto& entry : *deformers)
        {
            PuppetDeformer deformer;
            deformer.name = entry.is_object() ? entry.value("name", "") : std::string();
            if (deformer.name.empty())
            {
                error = "a deformer has no name";
                return false;
            }
            const std::string parent = entry.value("parent", "");
            deformer.parent = parent.empty() ? -1 : deformerIndex(parent);
            if (!parent.empty() && deformer.parent < 0)
            {
                error = "the deformer '" + deformer.name + "' hangs from '" + parent + "', which is not before it";
                return false;
            }
            const std::string kind = entry.value("type", "rotation");
            deformer.kind = kind == "warp" ? PuppetDeformerKind::Warp : PuppetDeformerKind::Rotation;
            std::size_t formCount = 1;
            if (!readKeys(entry, m_parameters, deformer.keys, formCount, error))
            {
                error = "deformer '" + deformer.name + "': " + error;
                return false;
            }
            std::vector<float> numbers;
            if (deformer.kind == PuppetDeformerKind::Rotation)
            {
                if (readFloats(entry, "pivot", numbers) && numbers.size() == 2)
                {
                    deformer.pivot[0] = numbers[0];
                    deformer.pivot[1] = numbers[1];
                }
            }
            else
            {
                deformer.columns = std::clamp(entry.value("columns", 1), 1, 64);
                deformer.rows = std::clamp(entry.value("rows", 1), 1, 64);
                if (!readFloats(entry, "bounds", numbers) || numbers.size() != 4 || !(numbers[2] > 0.f) || !(numbers[3] > 0.f))
                {
                    error = "the warp deformer '" + deformer.name + "' needs bounds [x, y, width, height]";
                    return false;
                }
                std::copy(numbers.begin(), numbers.end(), deformer.bounds);
            }
            // The form at rest, which a missing form is.
            PuppetDeformerForm rest;
            rest.pivot[0] = deformer.pivot[0];
            rest.pivot[1] = deformer.pivot[1];
            if (deformer.kind == PuppetDeformerKind::Warp)
            {
                for (int row = 0; row <= deformer.rows; ++row)
                {
                    for (int column = 0; column <= deformer.columns; ++column)
                    {
                        rest.points.push_back(deformer.bounds[0] + deformer.bounds[2] * static_cast<float>(column) / static_cast<float>(deformer.columns));
                        rest.points.push_back(deformer.bounds[1] + deformer.bounds[3] * static_cast<float>(row) / static_cast<float>(deformer.rows));
                    }
                }
            }
            deformer.forms.assign(formCount, rest);
            const auto forms = entry.find("forms");
            if (forms != entry.end() && forms->is_array())
            {
                for (std::size_t f = 0; f < forms->size() && f < formCount; ++f)
                {
                    const auto& form = (*forms)[f];
                    if (!form.is_object())
                    {
                        continue;
                    }
                    PuppetDeformerForm& made = deformer.forms[f];
                    if (readFloats(form, "pivot", numbers) && numbers.size() == 2)
                    {
                        made.pivot[0] = numbers[0];
                        made.pivot[1] = numbers[1];
                    }
                    made.angle = form.value("angle", 0.f);
                    made.scale = form.value("scale", 1.f);
                    if (readFloats(form, "points", numbers))
                    {
                        if (numbers.size() != rest.points.size())
                        {
                            error = "a form of the warp deformer '" + deformer.name + "' has the wrong number of points";
                            return false;
                        }
                        made.points = numbers;
                    }
                }
            }
            m_deformers.push_back(std::move(deformer));
        }
    }

    m_pieces.clear();
    std::vector<std::vector<std::string>> clipNames;
    const auto pieces = json.find("pieces");
    if (pieces != json.end() && pieces->is_array())
    {
        for (const auto& entry : *pieces)
        {
            PuppetPiece piece;
            piece.name = entry.is_object() ? entry.value("name", "") : std::string();
            if (piece.name.empty())
            {
                error = "a piece has no name";
                return false;
            }
            const std::string parent = entry.value("parent", "");
            piece.parent = parent.empty() ? -1 : deformerIndex(parent);
            if (!parent.empty() && piece.parent < 0)
            {
                error = "the piece '" + piece.name + "' hangs from '" + parent + "', which is not a deformer";
                return false;
            }
            PuppetPieceForm rest;
            rest.opacity = entry.value("opacity", 1.f);
            rest.order = entry.value("order", 0.f);
            std::vector<float> numbers;
            const auto shape = entry.find("shape");
            piece.isShape = shape != entry.end() && shape->is_object();
            if (piece.isShape)
            {
                if (!readShape(*shape, entry, piece, rest.vertices, error))
                {
                    return false;
                }
                if (!m_texture.empty() && !hasPlain)
                {
                    error = "the shape '" + piece.name + "' needs \"plain\" in the file: [u, v] of an opaque white point of the atlas";
                    return false;
                }
                m_shapes = true;
            }
            else
            {
                if (!readFloats(entry, "vertices", rest.vertices) || rest.vertices.size() < 6 || rest.vertices.size() % 2 != 0 ||
                    !readFloats(entry, "uvs", piece.uvs) || piece.uvs.size() != rest.vertices.size())
                {
                    error = "the piece '" + piece.name + "' needs vertices and as many uvs";
                    return false;
                }
                const auto indices = entry.find("indices");
                if (indices != entry.end() && indices->is_array())
                {
                    for (const auto& index : *indices)
                    {
                        if (index.is_number_unsigned() && index.get<std::uint32_t>() < rest.vertices.size() / 2)
                        {
                            piece.indices.push_back(index.get<std::uint32_t>());
                        }
                    }
                }
                if (piece.indices.size() < 3 || piece.indices.size() % 3 != 0)
                {
                    error = "the piece '" + piece.name + "' needs triangles over its own vertices";
                    return false;
                }
            }
            std::size_t formCount = 1;
            if (!readKeys(entry, m_parameters, piece.keys, formCount, error))
            {
                error = "piece '" + piece.name + "': " + error;
                return false;
            }
            piece.forms.assign(formCount, rest);
            const auto forms = entry.find("forms");
            if (forms != entry.end() && forms->is_array())
            {
                for (std::size_t f = 0; f < forms->size() && f < formCount; ++f)
                {
                    const auto& form = (*forms)[f];
                    if (!form.is_object())
                    {
                        continue;
                    }
                    PuppetPieceForm& made = piece.forms[f];
                    if (readFloats(form, "vertices", numbers))
                    {
                        if (numbers.size() != rest.vertices.size())
                        {
                            error = "a form of the piece '" + piece.name + "' has the wrong number of vertices";
                            return false;
                        }
                        made.vertices = numbers;
                    }
                    made.opacity = form.value("opacity", rest.opacity);
                    made.order = form.value("order", rest.order);
                }
            }
            const std::string blendName = entry.value("blend", "normal");
            if (blendName != "normal" && blendName != "multiply" && blendName != "add")
            {
                error = "the piece '" + piece.name + "' has the blend '" + blendName + "': it is normal, multiply or add";
                return false;
            }
            piece.blend = blendName == "multiply" ? PuppetBlend::Multiply : (blendName == "add" ? PuppetBlend::Add : PuppetBlend::Normal);
            if (const auto glow = entry.find("glow"); glow != entry.end())
            {
                const float times = glow->is_number() ? glow->get<float>() : -1.f;
                if (!(times >= 0.f) || !std::isfinite(times))
                {
                    error = "the piece '" + piece.name + "' has a glow that is not a number from 0 up";
                    return false;
                }
                piece.glow = times;
            }
            const auto layers = entry.find("layers");
            if (layers != entry.end() && layers->is_array())
            {
                for (const auto& item : *layers)
                {
                    PuppetLayer layer;
                    std::size_t layerForms = 1;
                    if (!item.is_object() || !readKeys(item, m_parameters, layer.keys, layerForms, error))
                    {
                        error = "piece '" + piece.name + "', a layer: " + (error.empty() ? std::string("not an object") : error);
                        return false;
                    }
                    if (layer.keys.parameters.empty())
                    {
                        error = "piece '" + piece.name + "': a layer needs keys";
                        return false;
                    }
                    layer.forms.assign(layerForms, PuppetLayerForm{});
                    const auto layerFormList = item.find("forms");
                    if (layerFormList != item.end() && layerFormList->is_array())
                    {
                        for (std::size_t f = 0; f < layerFormList->size() && f < layerForms; ++f)
                        {
                            const auto& form = (*layerFormList)[f];
                            if (!form.is_object())
                            {
                                continue;
                            }
                            PuppetLayerForm& made = layer.forms[f];
                            if (readFloats(form, "offsets", made.offsets) && made.offsets.size() != rest.vertices.size())
                            {
                                error = "a layer form of the piece '" + piece.name + "' has the wrong number of offsets";
                                return false;
                            }
                            made.order = form.value("order", 0.f);
                        }
                    }
                    piece.layers.push_back(std::move(layer));
                }
            }
            std::vector<std::string> names;
            const auto clips = entry.find("clip");
            if (clips != entry.end() && clips->is_array())
            {
                for (const auto& name : *clips)
                {
                    if (name.is_string())
                    {
                        names.push_back(name.get<std::string>());
                    }
                }
            }
            clipNames.push_back(std::move(names));
            m_pieces.push_back(std::move(piece));
        }
    }
    // A piece may be cut to one that comes after it in the file.
    for (std::size_t p = 0; p < m_pieces.size(); ++p)
    {
        for (const std::string& name : clipNames[p])
        {
            int found = -1;
            for (std::size_t other = 0; other < m_pieces.size(); ++other)
            {
                found = m_pieces[other].name == name ? static_cast<int>(other) : found;
            }
            if (found < 0 || found == static_cast<int>(p))
            {
                error = "the piece '" + m_pieces[p].name + "' is cut to '" + name + "', which is not another piece";
                return false;
            }
            m_pieces[p].clips.push_back(found);
        }
    }
    return true;
}

namespace
{

// The deformers as they are for some values of the parameters.
std::vector<Posed> poseDeformers(const std::vector<PuppetDeformer>& deformers, const std::vector<float>& at)
{
    std::vector<Posed> posed(deformers.size());
    for (std::size_t d = 0; d < deformers.size(); ++d)
    {
        const PuppetDeformer& deformer = deformers[d];
        const Blend blend = blendFor(deformer.keys, at);
        Posed& made = posed[d];
        float angle = 0.f;
        made.pivot[0] = made.pivot[1] = 0.f;
        made.scale = 0.f;
        if (deformer.kind == PuppetDeformerKind::Warp)
        {
            made.points.assign(deformer.forms[0].points.size(), 0.f);
        }
        for (int k = 0; k < blend.count; ++k)
        {
            const PuppetDeformerForm& form = deformer.forms[static_cast<std::size_t>(blend.form[k])];
            const float weight = blend.weight[k];
            made.pivot[0] += form.pivot[0] * weight;
            made.pivot[1] += form.pivot[1] * weight;
            made.scale += form.scale * weight;
            angle += form.angle * weight;
            for (std::size_t i = 0; i < made.points.size(); ++i)
            {
                made.points[i] += form.points[i] * weight;
            }
        }
        const float radians = angle * 3.14159265358979f / 180.f;
        made.cosine = std::cos(radians);
        made.sine = std::sin(radians);
    }
    return posed;
}

// The outline of a shape through its points: x, y of each point of it, in order. Between
// two points it is a curve that leaves each the way the outline is going there, which at a
// sharp point and at the ends of an open one is straight to the next.
void shapeOutline(const PuppetShape& shape, const std::vector<float>& control, std::vector<float>& out)
{
    out.clear();
    const int count = static_cast<int>(control.size() / 2);
    if (count < 2)
    {
        return;
    }
    const bool closed = shape.closed && count >= 3;
    const auto at = [&](int i, int axis) { return control[static_cast<std::size_t>(i) * 2 + static_cast<std::size_t>(axis)]; };
    const auto corner = [&](int i) {
        return (!closed && (i == 0 || i == count - 1)) ||
               (static_cast<std::size_t>(i) < shape.sharp.size() && shape.sharp[static_cast<std::size_t>(i)] != 0);
    };
    // The way the outline goes at each point: between the way it comes and the way it leaves.
    std::vector<float> way(static_cast<std::size_t>(count) * 2, 0.f);
    for (int i = 0; i < count; ++i)
    {
        const int before = (i + count - 1) % count;
        const int after = (i + 1) % count;
        const float in[2] = {at(i, 0) - at(before, 0), at(i, 1) - at(before, 1)};
        const float to[2] = {at(after, 0) - at(i, 0), at(after, 1) - at(i, 1)};
        const float inLength = std::sqrt(in[0] * in[0] + in[1] * in[1]);
        const float toLength = std::sqrt(to[0] * to[0] + to[1] * to[1]);
        float x = 0.f;
        float y = 0.f;
        if (inLength > 1.0e-6f)
        {
            x += in[0] / inLength;
            y += in[1] / inLength;
        }
        if (toLength > 1.0e-6f)
        {
            x += to[0] / toLength;
            y += to[1] / toLength;
        }
        const float length = std::sqrt(x * x + y * y);
        if (length > 1.0e-6f)
        {
            way[static_cast<std::size_t>(i) * 2] = x / length;
            way[static_cast<std::size_t>(i) * 2 + 1] = y / length;
        }
    }
    const int spans = closed ? count : count - 1;
    const int steps = std::clamp(shape.steps, 1, 32);
    for (int s = 0; s < spans; ++s)
    {
        const int a = s;
        const int b = (s + 1) % count;
        const float chord[2] = {at(b, 0) - at(a, 0), at(b, 1) - at(a, 1)};
        const float length = std::sqrt(chord[0] * chord[0] + chord[1] * chord[1]);
        const bool cornerA = corner(a);
        const bool cornerB = corner(b);
        const float* wayA = &way[static_cast<std::size_t>(a) * 2];
        const float* wayB = &way[static_cast<std::size_t>(b) * 2];
        // How long the pull at each end is: the chord, and more the more the outline turns
        // between the two, which is what makes points spaced round a circle draw a circle.
        float pull = length;
        if (!cornerA && !cornerB)
        {
            const float turn = std::acos(std::clamp(wayA[0] * wayB[0] + wayA[1] * wayB[1], -1.f, 1.f));
            const float cosine = std::cos(turn * 0.25f);
            pull = length / (cosine * cosine);
        }
        const float fromA[2] = {cornerA ? chord[0] : wayA[0] * pull, cornerA ? chord[1] : wayA[1] * pull};
        const float intoB[2] = {cornerB ? chord[0] : wayB[0] * pull, cornerB ? chord[1] : wayB[1] * pull};
        const int parts = cornerA && cornerB ? 1 : steps;
        for (int k = 0; k < parts; ++k)
        {
            const float t = static_cast<float>(k) / static_cast<float>(parts);
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float h00 = 2.f * t3 - 3.f * t2 + 1.f;
            const float h10 = t3 - 2.f * t2 + t;
            const float h01 = -2.f * t3 + 3.f * t2;
            const float h11 = t3 - t2;
            out.push_back(h00 * at(a, 0) + h10 * fromA[0] + h01 * at(b, 0) + h11 * intoB[0]);
            out.push_back(h00 * at(a, 1) + h10 * fromA[1] + h01 * at(b, 1) + h11 * intoB[1]);
        }
    }
    if (!closed)
    {
        out.push_back(at(count - 1, 0));
        out.push_back(at(count - 1, 1));
    }
}

// Triangles over what a closed outline encloses (x, y of each of its points): the corners
// of each, as the outline's points. An ear at a time is cut off it. None for an outline
// that encloses nothing.
void fillOutline(const std::vector<float>& outline, std::vector<std::uint32_t>& indices)
{
    indices.clear();
    const std::size_t count = outline.size() / 2;
    if (count < 3)
    {
        return;
    }
    double area = 0.0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const std::size_t j = (i + 1) % count;
        area += static_cast<double>(outline[i * 2]) * outline[j * 2 + 1] - static_cast<double>(outline[j * 2]) * outline[i * 2 + 1];
    }
    // Under a thousandth of a pixel of the canvas there is nothing to see.
    if (std::fabs(area) < 1.0e-3)
    {
        return;
    }
    const float side = area > 0.0 ? 1.f : -1.f;
    const auto turn = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c) {
        const float* pa = &outline[static_cast<std::size_t>(a) * 2];
        const float* pb = &outline[static_cast<std::size_t>(b) * 2];
        const float* pc = &outline[static_cast<std::size_t>(c) * 2];
        return ((pb[0] - pa[0]) * (pc[1] - pa[1]) - (pb[1] - pa[1]) * (pc[0] - pa[0])) * side;
    };
    std::vector<std::uint32_t> ring(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        ring[i] = static_cast<std::uint32_t>(i);
    }
    constexpr float kFlat = 1.0e-7f;
    // The triangles cannot cover more than the outline encloses. One that would is of an
    // outline that goes back over itself (a lid shut on the other, point over point): it is
    // left out, so what encloses nothing draws nothing.
    double left = std::fabs(area) * 1.001 + 1.0e-4;
    const auto take = [&](std::uint32_t a, std::uint32_t b, std::uint32_t c, float size) {
        if (size > kFlat && static_cast<double>(size) <= left)
        {
            left -= static_cast<double>(size);
            indices.insert(indices.end(), {a, b, c});
        }
    };
    std::size_t at = 0;
    std::size_t passed = 0;
    while (ring.size() > 3)
    {
        const std::size_t n = ring.size();
        at %= n;
        const std::uint32_t before = ring[(at + n - 1) % n];
        const std::uint32_t here = ring[at];
        const std::uint32_t after = ring[(at + 1) % n];
        const float bend = turn(before, here, after);
        // An ear has no other point in it or on its sides: one on the side it is cut
        // along would be left touching the rest. Points at its own corners do not count.
        const auto same = [&](std::uint32_t a, std::uint32_t b) {
            return outline[static_cast<std::size_t>(a) * 2] == outline[static_cast<std::size_t>(b) * 2] &&
                   outline[static_cast<std::size_t>(a) * 2 + 1] == outline[static_cast<std::size_t>(b) * 2 + 1];
        };
        bool ear = bend > kFlat;
        for (std::size_t k = 0; ear && k < n; ++k)
        {
            const std::uint32_t other = ring[k];
            if (other != before && other != here && other != after && !same(other, before) && !same(other, here) &&
                !same(other, after) && turn(before, here, other) >= 0.f && turn(here, after, other) >= 0.f &&
                turn(after, before, other) >= 0.f)
            {
                ear = false;
            }
        }
        // A point on a straight run encloses nothing and goes with no triangle. With no
        // ear left to find, the outline crosses itself: a corner goes anyway.
        if (ear || std::fabs(bend) <= kFlat || passed >= n)
        {
            take(before, here, after, bend);
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(at));
            passed = 0;
        }
        else
        {
            ++at;
            ++passed;
        }
    }
    take(ring[0], ring[1], ring[2], turn(ring[0], ring[1], ring[2]));
}

// What is drawn of a shape: the triangles of its fill and, apart, those of its line. A
// corner's u is how opaque it is there (1, and 0 at the far side of a soft edge).
struct ShapeMesh
{
    std::vector<Corner> fill;
    std::vector<std::uint32_t> fillIndices;
    std::vector<Corner> line;
    std::vector<std::uint32_t> lineIndices;
};

// outline is the shape's outline as it is drawn and triangles those over what it encloses
// (fillOutline). soft: the edges fade out over the shape's feather.
void buildShape(
    const PuppetShape& shape, const std::vector<float>& outline, const std::vector<std::uint32_t>& triangles, bool soft, ShapeMesh& out)
{
    out = {};
    const std::size_t count = outline.size() / 2;
    const bool closed = shape.closed && count >= 3;
    if (count < 2)
    {
        return;
    }
    // Which way is out of a closed one, by the way its points go round.
    double area = 0.0;
    for (std::size_t i = 0; closed && i < count; ++i)
    {
        const std::size_t j = (i + 1) % count;
        area += static_cast<double>(outline[i * 2]) * outline[j * 2 + 1] - static_cast<double>(outline[j * 2]) * outline[i * 2 + 1];
    }
    const float side = area < 0.0 ? -1.f : 1.f;
    // At each point, the way across the outline (out of a closed one), long enough to keep
    // the width round a corner, and how far along the outline the point is, 0 to 1.
    std::vector<float> across(count * 2, 0.f);
    std::vector<float> along(count, 0.f);
    float total = 0.f;
    for (std::size_t i = 0; i < count; ++i)
    {
        const bool hasBefore = closed || i > 0;
        const bool hasAfter = closed || i + 1 < count;
        const std::size_t before = (i + count - 1) % count;
        const std::size_t after = (i + 1) % count;
        float in[2] = {outline[i * 2] - outline[before * 2], outline[i * 2 + 1] - outline[before * 2 + 1]};
        float to[2] = {outline[after * 2] - outline[i * 2], outline[after * 2 + 1] - outline[i * 2 + 1]};
        float inLength = hasBefore ? std::sqrt(in[0] * in[0] + in[1] * in[1]) : 0.f;
        float toLength = hasAfter ? std::sqrt(to[0] * to[0] + to[1] * to[1]) : 0.f;
        if (i > 0)
        {
            total += inLength;
            along[i] = total;
        }
        if (inLength <= 1.0e-6f && toLength <= 1.0e-6f)
        {
            continue;
        }
        if (inLength <= 1.0e-6f)
        {
            in[0] = to[0];
            in[1] = to[1];
            inLength = toLength;
        }
        if (toLength <= 1.0e-6f)
        {
            to[0] = in[0];
            to[1] = in[1];
            toLength = inLength;
        }
        const float first[2] = {in[1] / inLength * side, -in[0] / inLength * side};
        const float second[2] = {to[1] / toLength * side, -to[0] / toLength * side};
        float x = first[0] + second[0];
        float y = first[1] + second[1];
        const float length = std::sqrt(x * x + y * y);
        if (length < 1.0e-4f)
        {
            // It turns right back: across the way it leaves.
            x = second[0];
            y = second[1];
        }
        else
        {
            // No longer than twice the width, however sharp the corner.
            const float reach = 1.f / std::max((x * second[0] + y * second[1]) / length, 0.5f);
            x = x / length * reach;
            y = y / length * reach;
        }
        across[i * 2] = x;
        across[i * 2 + 1] = y;
    }
    if (closed)
    {
        const float last[2] = {outline[0] - outline[(count - 1) * 2], outline[1] - outline[(count - 1) * 2 + 1]};
        total += std::sqrt(last[0] * last[0] + last[1] * last[1]);
    }
    const float feather = soft ? shape.feather : 0.f;
    const std::uint32_t points = static_cast<std::uint32_t>(count);
    const std::uint32_t segments = closed ? points : points - 1;

    if (closed && shape.fill && !triangles.empty())
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            out.fill.push_back({outline[i * 2], outline[i * 2 + 1], 1.f, 0.f});
        }
        out.fillIndices = triangles;
        // Its edge fades out past the outline, unless a line is drawn over it.
        if (feather > 0.f && !(shape.line > 0.f))
        {
            for (std::size_t i = 0; i < count; ++i)
            {
                out.fill.push_back({outline[i * 2] + across[i * 2] * feather, outline[i * 2 + 1] + across[i * 2 + 1] * feather, 0.f, 0.f});
            }
            for (std::uint32_t i = 0; i < segments; ++i)
            {
                const std::uint32_t j = (i + 1) % points;
                out.fillIndices.insert(out.fillIndices.end(), {i, j, points + j, i, points + j, points + i});
            }
        }
    }
    if (!(shape.line > 0.f))
    {
        return;
    }
    // The line: at each point its two sides and, soft, the far side of each one's edge.
    const std::uint32_t wide = feather > 0.f ? 4u : 2u;
    for (std::size_t i = 0; i < count; ++i)
    {
        float half = shape.line * 0.5f;
        if (!closed && total > 0.f)
        {
            // Thinner toward an end: fast at first, so the point is not a needle.
            const float where = along[i] / total;
            if (shape.taper[0] > 0.f)
            {
                const float part = std::min(where / shape.taper[0], 1.f);
                half *= part * (2.f - part);
            }
            if (shape.taper[1] > 0.f)
            {
                const float part = std::min((1.f - where) / shape.taper[1], 1.f);
                half *= part * (2.f - part);
            }
        }
        const float x = outline[i * 2];
        const float y = outline[i * 2 + 1];
        const float ax = across[i * 2];
        const float ay = across[i * 2 + 1];
        if (wide == 4u)
        {
            // The edge is no wider than the line's half: a point stays a point.
            const float edge = half + std::min(feather, half);
            out.line.push_back({x + ax * edge, y + ay * edge, 0.f, 0.f});
            out.line.push_back({x + ax * half, y + ay * half, 1.f, 0.f});
            out.line.push_back({x - ax * half, y - ay * half, 1.f, 0.f});
            out.line.push_back({x - ax * edge, y - ay * edge, 0.f, 0.f});
        }
        else
        {
            out.line.push_back({x + ax * half, y + ay * half, 1.f, 0.f});
            out.line.push_back({x - ax * half, y - ay * half, 1.f, 0.f});
        }
    }
    for (std::uint32_t i = 0; i < segments; ++i)
    {
        const std::uint32_t a = i * wide;
        const std::uint32_t b = ((i + 1) % points) * wide;
        for (std::uint32_t k = 0; k + 1 < wide; ++k)
        {
            out.lineIndices.insert(out.lineIndices.end(), {a + k, b + k, b + k + 1, a + k, b + k + 1, a + k + 1});
        }
    }
}

// What a piece's layers add for some values: to each of its vertices, and to its order.
void addLayers(const PuppetPiece& piece, const std::vector<float>& at, std::vector<float>& points, float& order)
{
    for (const PuppetLayer& layer : piece.layers)
    {
        const Blend blend = blendFor(layer.keys, at);
        for (int k = 0; k < blend.count; ++k)
        {
            const PuppetLayerForm& form = layer.forms[static_cast<std::size_t>(blend.form[k])];
            const float weight = blend.weight[k];
            if (weight == 0.f)
            {
                continue;
            }
            order += form.order * weight;
            for (std::size_t i = 0; i < form.offsets.size() && i < points.size(); ++i)
            {
                points[i] += form.offsets[i] * weight;
            }
        }
    }
}

} // namespace

bool PuppetAsset::shapePiece(int index, const float* values, std::size_t count, std::vector<float>& points) const
{
    points.clear();
    if (index < 0 || index >= static_cast<int>(m_pieces.size()))
    {
        return false;
    }
    std::vector<float> at(m_parameters.size());
    for (std::size_t p = 0; p < m_parameters.size(); ++p)
    {
        at[p] = values && p < count ? values[p] : m_parameters[p].rest;
    }
    const std::vector<Posed> posed = poseDeformers(m_deformers, at);
    const PuppetPiece& piece = m_pieces[static_cast<std::size_t>(index)];
    const Blend blend = blendFor(piece.keys, at);
    points.assign(piece.forms[0].vertices.size(), 0.f);
    for (int k = 0; k < blend.count; ++k)
    {
        const PuppetPieceForm& form = piece.forms[static_cast<std::size_t>(blend.form[k])];
        for (std::size_t i = 0; i < points.size(); ++i)
        {
            points[i] += form.vertices[i] * blend.weight[k];
        }
    }
    float order = 0.f;
    addLayers(piece, at, points, order);
    for (int d = piece.parent; d >= 0; d = m_deformers[static_cast<std::size_t>(d)].parent)
    {
        for (std::size_t i = 0; i + 1 < points.size(); i += 2)
        {
            deform(m_deformers[static_cast<std::size_t>(d)], posed[static_cast<std::size_t>(d)], points[i], points[i + 1]);
        }
    }
    return true;
}

bool PuppetAsset::poseDeformer(int index, const float* values, std::size_t count, PuppetDeformerForm& out) const
{
    out = {};
    if (index < 0 || index >= static_cast<int>(m_deformers.size()))
    {
        return false;
    }
    std::vector<float> at(m_parameters.size());
    for (std::size_t p = 0; p < m_parameters.size(); ++p)
    {
        at[p] = values && p < count ? values[p] : m_parameters[p].rest;
    }
    const PuppetDeformer& deformer = m_deformers[static_cast<std::size_t>(index)];
    const Blend blend = blendFor(deformer.keys, at);
    out.scale = 0.f;
    out.points.assign(deformer.forms[0].points.size(), 0.f);
    for (int k = 0; k < blend.count; ++k)
    {
        const PuppetDeformerForm& form = deformer.forms[static_cast<std::size_t>(blend.form[k])];
        const float weight = blend.weight[k];
        out.pivot[0] += form.pivot[0] * weight;
        out.pivot[1] += form.pivot[1] * weight;
        out.angle += form.angle * weight;
        out.scale += form.scale * weight;
        for (std::size_t i = 0; i < out.points.size(); ++i)
        {
            out.points[i] += form.points[i] * weight;
        }
    }
    return true;
}

void PuppetAsset::deformPoint(int deformer, const float* values, std::size_t count, float& x, float& y) const
{
    if (deformer < 0 || deformer >= static_cast<int>(m_deformers.size()))
    {
        return;
    }
    std::vector<float> at(m_parameters.size());
    for (std::size_t p = 0; p < m_parameters.size(); ++p)
    {
        at[p] = values && p < count ? values[p] : m_parameters[p].rest;
    }
    const std::vector<Posed> posed = poseDeformers(m_deformers, at);
    for (int d = deformer; d >= 0; d = m_deformers[static_cast<std::size_t>(d)].parent)
    {
        deform(m_deformers[static_cast<std::size_t>(d)], posed[static_cast<std::size_t>(d)], x, y);
    }
}

void PuppetAsset::evaluate(const float* values, std::size_t count, PuppetPose& out) const
{
    evaluate(values, count, nullptr, 0, out);
}

int PuppetAsset::findPiece(const std::string& name) const
{
    for (std::size_t p = 0; p < m_pieces.size(); ++p)
    {
        if (m_pieces[p].name == name)
        {
            return static_cast<int>(p);
        }
    }
    return -1;
}

void PuppetAsset::evaluate(
    const float* values, std::size_t count, const float* colors, std::size_t pieceCount, PuppetPose& out) const
{
    evaluate(values, count, colors, pieceCount, true, out);
}

void PuppetAsset::evaluate(
    const float* values, std::size_t count, const float* colors, std::size_t pieceCount, bool softEdges, PuppetPose& out) const
{
    out.vertices.clear();
    out.indices.clear();
    out.runs.clear();
    std::vector<float> at(m_parameters.size());
    for (std::size_t p = 0; p < m_parameters.size(); ++p)
    {
        at[p] = values && p < count ? values[p] : m_parameters[p].rest;
    }

    // The deformers as they are for these values.
    std::vector<Posed> posed(m_deformers.size());
    for (std::size_t d = 0; d < m_deformers.size(); ++d)
    {
        const PuppetDeformer& deformer = m_deformers[d];
        const Blend blend = blendFor(deformer.keys, at);
        Posed& made = posed[d];
        float angle = 0.f;
        made.pivot[0] = made.pivot[1] = 0.f;
        made.scale = 0.f;
        if (deformer.kind == PuppetDeformerKind::Warp)
        {
            made.points.assign(deformer.forms[0].points.size(), 0.f);
        }
        for (int k = 0; k < blend.count; ++k)
        {
            const PuppetDeformerForm& form = deformer.forms[static_cast<std::size_t>(blend.form[k])];
            const float weight = blend.weight[k];
            made.pivot[0] += form.pivot[0] * weight;
            made.pivot[1] += form.pivot[1] * weight;
            made.scale += form.scale * weight;
            angle += form.angle * weight;
            for (std::size_t i = 0; i < made.points.size(); ++i)
            {
                made.points[i] += form.points[i] * weight;
            }
        }
        const float radians = angle * 3.14159265358979f / 180.f;
        made.cosine = std::cos(radians);
        made.sine = std::sin(radians);
    }

    // Each piece in its own form, then through the deformers above it.
    struct Shaped
    {
        // A shape's are those of its outline, not the few it is given by.
        std::vector<float> points;
        // A closed shape's triangles over them. Another piece's are its own.
        std::vector<std::uint32_t> indices;
        float opacity = 1.f;
        float order = 0.f;
    };
    std::vector<Shaped> shaped(m_pieces.size());
    for (std::size_t p = 0; p < m_pieces.size(); ++p)
    {
        const PuppetPiece& piece = m_pieces[p];
        const Blend blend = blendFor(piece.keys, at);
        Shaped& made = shaped[p];
        made.points.assign(piece.forms[0].vertices.size(), 0.f);
        made.opacity = 0.f;
        made.order = 0.f;
        for (int k = 0; k < blend.count; ++k)
        {
            const PuppetPieceForm& form = piece.forms[static_cast<std::size_t>(blend.form[k])];
            const float weight = blend.weight[k];
            made.opacity += form.opacity * weight;
            made.order += form.order * weight;
            for (std::size_t i = 0; i < made.points.size(); ++i)
            {
                made.points[i] += form.vertices[i] * weight;
            }
        }
        addLayers(piece, at, made.points, made.order);
        if (piece.isShape)
        {
            // The outline first, then the deformers: a warp bends the curve, not its few points.
            std::vector<float> outline;
            shapeOutline(piece.shape, made.points, outline);
            made.points = std::move(outline);
        }
        for (int d = piece.parent; d >= 0; d = m_deformers[static_cast<std::size_t>(d)].parent)
        {
            for (std::size_t i = 0; i + 1 < made.points.size(); i += 2)
            {
                deform(m_deformers[static_cast<std::size_t>(d)], posed[static_cast<std::size_t>(d)], made.points[i], made.points[i + 1]);
            }
        }
        if (piece.isShape && piece.shape.closed)
        {
            fillOutline(made.points, made.indices);
        }
    }
    // The triangles a piece is as a mask: a shape's are over what its outline encloses.
    const auto trianglesOf = [&](int index) -> const std::vector<std::uint32_t>& {
        const PuppetPiece& piece = m_pieces[static_cast<std::size_t>(index)];
        return piece.isShape ? shaped[static_cast<std::size_t>(index)].indices : piece.indices;
    };

    // In order, the lowest first; pieces of the same order keep the file's.
    std::vector<int> sequence(m_pieces.size());
    for (std::size_t p = 0; p < m_pieces.size(); ++p)
    {
        sequence[p] = static_cast<int>(p);
    }
    std::stable_sort(sequence.begin(), sequence.end(), [&](int a, int b) {
        return shaped[static_cast<std::size_t>(a)].order < shaped[static_cast<std::size_t>(b)].order;
    });

    // The boxes of the meshes pieces are cut to, made when first needed.
    std::vector<std::vector<float>> maskBoxes(m_pieces.size());
    float layer = 0.f;
    vector3 pieceColor{1.f, 1.f, 1.f};
    const auto corner = [&](float x, float y, float u, float v, float opacity) {
        Vertex vertex{};
        vertex.position = {x, y, layer};
        vertex.texCoord = {u, v};
        vertex.normal = {0.f, 0.f, 1.f};
        vertex.tangent = {1.f, 0.f, 0.f};
        vertex.color = pieceColor;
        vertex.alpha = opacity;
        out.vertices.push_back(vertex);
    };
    // The boxes of the meshes a piece is cut to: of each whole mesh (left, right, top,
    // bottom), then of each of its triangles.
    const auto boxMasks = [&](const PuppetPiece& piece) {
        for (int mask : piece.clips)
        {
            std::vector<float>& boxes = maskBoxes[static_cast<std::size_t>(mask)];
            if (!boxes.empty())
            {
                continue;
            }
            const std::vector<std::uint32_t>& maskTriangles = trianglesOf(mask);
            const std::vector<float>& points = shaped[static_cast<std::size_t>(mask)].points;
            boxes = {1.0e30f, -1.0e30f, 1.0e30f, -1.0e30f};
            for (std::size_t m = 0; m + 2 < maskTriangles.size(); m += 3)
            {
                float box[4] = {1.0e30f, -1.0e30f, 1.0e30f, -1.0e30f};
                for (std::size_t k = 0; k < 3; ++k)
                {
                    const float* p = &points[static_cast<std::size_t>(maskTriangles[m + k]) * 2];
                    box[0] = std::min(box[0], p[0]);
                    box[1] = std::max(box[1], p[0]);
                    box[2] = std::min(box[2], p[1]);
                    box[3] = std::max(box[3], p[1]);
                }
                boxes.insert(boxes.end(), box, box + 4);
                boxes[0] = std::min(boxes[0], box[0]);
                boxes[1] = std::max(boxes[1], box[1]);
                boxes[2] = std::min(boxes[2], box[2]);
                boxes[3] = std::max(boxes[3], box[3]);
            }
        }
    };
    // One triangle of a piece cut to the meshes it names: against each of their triangles,
    // but for those whose boxes do not meet. put lays down a corner of what is left.
    const auto cut = [&](const PuppetPiece& piece, const Corner* triangle, const auto& put) {
        // Its box: a triangle of the mask wholly outside it cuts nothing.
        const float boxLeft = std::min({triangle[0].x, triangle[1].x, triangle[2].x});
        const float boxRight = std::max({triangle[0].x, triangle[1].x, triangle[2].x});
        const float boxTop = std::min({triangle[0].y, triangle[1].y, triangle[2].y});
        const float boxBottom = std::max({triangle[0].y, triangle[1].y, triangle[2].y});
        for (int mask : piece.clips)
        {
            const std::vector<std::uint32_t>& maskTriangles = trianglesOf(mask);
            const std::vector<float>& points = shaped[static_cast<std::size_t>(mask)].points;
            const std::vector<float>& boxes = maskBoxes[static_cast<std::size_t>(mask)];
            if (boxes[1] < boxLeft || boxes[0] > boxRight || boxes[3] < boxTop || boxes[2] > boxBottom)
            {
                continue;
            }
            for (std::size_t m = 0; m + 2 < maskTriangles.size(); m += 3)
            {
                const float* box = &boxes[4 + m / 3 * 4];
                if (box[1] < boxLeft || box[0] > boxRight || box[3] < boxTop || box[2] > boxBottom)
                {
                    continue;
                }
                const float* a = &points[static_cast<std::size_t>(maskTriangles[m]) * 2];
                const float* b = &points[static_cast<std::size_t>(maskTriangles[m + 1]) * 2];
                const float* c = &points[static_cast<std::size_t>(maskTriangles[m + 2]) * 2];
                const float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
                if (std::fabs(area) < 1.0e-9f)
                {
                    continue;
                }
                const float side = area > 0.f ? 1.f : -1.f;
                Corner first[kMostCorners];
                Corner second[kMostCorners];
                int corners = cutByEdge(triangle, 3, first, a, b, side);
                corners = corners >= 3 ? cutByEdge(first, corners, second, b, c, side) : 0;
                corners = corners >= 3 ? cutByEdge(second, corners, first, c, a, side) : 0;
                if (corners < 3)
                {
                    continue;
                }
                const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
                for (int k = 0; k < corners; ++k)
                {
                    put(first[k]);
                }
                for (std::uint32_t k = 1; k + 1 < static_cast<std::uint32_t>(corners); ++k)
                {
                    out.indices.push_back(base);
                    out.indices.push_back(base + k);
                    out.indices.push_back(base + k + 1);
                }
            }
        }
    };
    for (int index : sequence)
    {
        const PuppetPiece& piece = m_pieces[static_cast<std::size_t>(index)];
        const Shaped& made = shaped[static_cast<std::size_t>(index)];
        const float opacity = std::clamp(made.opacity, 0.f, 1.f);
        const bool adds = piece.blend == PuppetBlend::Add;
        // Nothing to draw: it is not seen, or the light it adds is none.
        if (opacity <= 0.f || (adds && piece.glow <= 0.f))
        {
            continue;
        }
        layer += 1.f;
        pieceColor = {1.f, 1.f, 1.f};
        if (colors && static_cast<std::size_t>(index) < pieceCount)
        {
            const float* color = colors + static_cast<std::size_t>(index) * 3;
            pieceColor = {color[0], color[1], color[2]};
        }
        // A new run where the way it is laid over changes, or how much light it adds.
        const float glow = adds ? piece.glow : 1.f;
        if (out.runs.empty() || out.runs.back().blend != piece.blend || out.runs.back().glow != glow)
        {
            const std::uint32_t start = static_cast<std::uint32_t>(out.indices.size());
            if (!out.runs.empty())
            {
                out.runs.back().indexCount = start - out.runs.back().indexOffset;
            }
            out.runs.push_back({start, 0, piece.blend, glow});
        }
        boxMasks(piece);
        if (piece.isShape)
        {
            // Its fill, then its line over it a layer further: each in its colour over the
            // white point of the atlas, the piece's colour over both.
            // A piece that multiplies or adds is drawn by its alpha whatever the rest is: its edge fades.
            ShapeMesh mesh;
            buildShape(piece.shape, made.points, made.indices, softEdges || piece.blend != PuppetBlend::Normal, mesh);
            const vector3 tint = pieceColor;
            bool laid = false;
            const auto lay = [&](const std::vector<Corner>& points, const std::vector<std::uint32_t>& triangles, const float* rgba) {
                const float most = rgba[3] * opacity;
                if (triangles.empty() || most <= 0.f)
                {
                    return;
                }
                if (laid)
                {
                    layer += 1.f;
                }
                laid = true;
                pieceColor = {tint.x * rgba[0], tint.y * rgba[1], tint.z * rgba[2]};
                if (piece.clips.empty())
                {
                    const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
                    for (const Corner& point : points)
                    {
                        corner(point.x, point.y, m_plain[0], m_plain[1], point.u * most);
                    }
                    for (std::uint32_t vertex : triangles)
                    {
                        out.indices.push_back(base + vertex);
                    }
                    return;
                }
                for (std::size_t t = 0; t + 2 < triangles.size(); t += 3)
                {
                    const Corner triangle[3] = {points[triangles[t]], points[triangles[t + 1]], points[triangles[t + 2]]};
                    cut(piece, triangle, [&](const Corner& point) { corner(point.x, point.y, m_plain[0], m_plain[1], point.u * most); });
                }
            };
            lay(mesh.fill, mesh.fillIndices, piece.shape.color);
            lay(mesh.line, mesh.lineIndices, piece.shape.lineColor);
            continue;
        }
        if (piece.clips.empty())
        {
            const std::uint32_t base = static_cast<std::uint32_t>(out.vertices.size());
            for (std::size_t i = 0; i + 1 < made.points.size(); i += 2)
            {
                corner(made.points[i], made.points[i + 1], piece.uvs[i], piece.uvs[i + 1], opacity);
            }
            for (std::uint32_t vertex : piece.indices)
            {
                out.indices.push_back(base + vertex);
            }
            continue;
        }
        for (std::size_t t = 0; t + 2 < piece.indices.size(); t += 3)
        {
            Corner triangle[3];
            for (int c = 0; c < 3; ++c)
            {
                const std::size_t v = static_cast<std::size_t>(piece.indices[t + static_cast<std::size_t>(c)]) * 2;
                triangle[c] = {made.points[v], made.points[v + 1], piece.uvs[v], piece.uvs[v + 1]};
            }
            cut(piece, triangle, [&](const Corner& point) { corner(point.x, point.y, point.u, point.v, opacity); });
        }
    }
    if (!out.runs.empty())
    {
        out.runs.back().indexCount = static_cast<std::uint32_t>(out.indices.size()) - out.runs.back().indexOffset;
    }
}

bool PuppetPieceColors::set(const std::string& piece, const vector3& color)
{
    const bool white = color.x == 1.f && color.y == 1.f && color.z == 1.f;
    for (std::size_t i = 0; i < m_colors.size(); ++i)
    {
        if (m_colors[i].first != piece)
        {
            continue;
        }
        if (white)
        {
            m_colors.erase(m_colors.begin() + static_cast<std::ptrdiff_t>(i));
            return true;
        }
        const vector3& held = m_colors[i].second;
        if (held.x == color.x && held.y == color.y && held.z == color.z)
        {
            return false;
        }
        m_colors[i].second = color;
        return true;
    }
    if (white || piece.empty())
    {
        return false;
    }
    m_colors.push_back({piece, color});
    return true;
}

vector3 PuppetPieceColors::get(const std::string& piece) const
{
    for (const auto& entry : m_colors)
    {
        if (entry.first == piece)
        {
            return entry.second;
        }
    }
    return {1.f, 1.f, 1.f};
}

bool PuppetPieceColors::clear()
{
    const bool had = !m_colors.empty();
    m_colors.clear();
    return had;
}

void PuppetPieceColors::resolve(const PuppetAsset& asset, std::vector<float>& out) const
{
    out.clear();
    for (const auto& entry : m_colors)
    {
        const int piece = asset.findPiece(entry.first);
        if (piece < 0)
        {
            continue;
        }
        if (out.empty())
        {
            out.assign(asset.pieces().size() * 3, 1.f);
        }
        out[static_cast<std::size_t>(piece) * 3] = entry.second.x;
        out[static_cast<std::size_t>(piece) * 3 + 1] = entry.second.y;
        out[static_cast<std::size_t>(piece) * 3 + 2] = entry.second.z;
    }
}

} // namespace mh
