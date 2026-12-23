#include "PuppetEdit.h"

#include "PuppetImport.h"
#include "UiAtlasPack.h"

#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/PuppetAsset.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace mh::editor
{
namespace
{

using Json = nlohmann::json;

// What the engine makes of it: the test every change must pass.
bool reads(const Json& puppet, std::string& error)
{
    mh::PuppetAsset asset;
    return asset.parse(puppet.dump(), error);
}

bool numbers(const Json& from, std::vector<float>& out)
{
    out.clear();
    if (!from.is_array())
    {
        return false;
    }
    for (const auto& value : from)
    {
        if (!value.is_number() || !std::isfinite(value.get<float>()))
        {
            return false;
        }
        out.push_back(value.get<float>());
    }
    return true;
}

Json floats(const std::vector<float>& values)
{
    Json out = Json::array();
    for (float value : values)
    {
        out.push_back(value);
    }
    return out;
}

Json* pieceOf(Json& puppet, const std::string& name, std::string& error)
{
    const int index = findPuppetPiece(puppet, name);
    if (index < 0)
    {
        error = "there is no piece '" + name + "'";
        return nullptr;
    }
    return &puppet["pieces"][static_cast<std::size_t>(index)];
}

float restOf(const Json& puppet, const std::string& parameter)
{
    const auto parameters = puppet.find("parameters");
    if (parameters != puppet.end() && parameters->is_array())
    {
        for (const auto& entry : *parameters)
        {
            if (entry.is_object() && entry.value("name", "") == parameter)
            {
                return entry.value("rest", 0.f);
            }
        }
    }
    return 0.f;
}

bool hasParameter(const Json& puppet, const std::string& parameter)
{
    const auto parameters = puppet.find("parameters");
    if (parameters != puppet.end() && parameters->is_array())
    {
        for (const auto& entry : *parameters)
        {
            if (entry.is_object() && entry.value("name", "") == parameter)
            {
                return true;
            }
        }
    }
    return false;
}

// A piece's keys and forms, all of them written out.
struct PieceForms
{
    std::vector<std::string> parameters;
    std::vector<std::vector<float>> points;
    std::vector<std::vector<float>> vertices;
    std::vector<float> opacity;
    std::vector<float> order;
};

bool readForms(const Json& piece, PieceForms& out, std::string& error)
{
    out = {};
    std::vector<float> rest;
    // A shape that is a line may have two points.
    if (!piece.contains("vertices") || !numbers(piece["vertices"], rest) || rest.size() < (piece.contains("shape") ? 4u : 6u))
    {
        error = "the piece has no vertices";
        return false;
    }
    std::size_t count = 1;
    const auto keys = piece.find("keys");
    if (keys != piece.end() && keys->is_object() && keys->contains("parameters") && (*keys)["parameters"].is_array())
    {
        const auto& points = keys->contains("points") ? (*keys)["points"] : Json::array();
        for (std::size_t p = 0; p < (*keys)["parameters"].size(); ++p)
        {
            std::vector<float> values;
            if (!(*keys)["parameters"][p].is_string() || p >= points.size() || !numbers(points[p], values) || values.empty())
            {
                error = "the piece's keys are not read";
                return false;
            }
            out.parameters.push_back((*keys)["parameters"][p].get<std::string>());
            out.points.push_back(values);
            count *= values.size();
        }
    }
    const float restOpacity = piece.value("opacity", 1.f);
    const float restOrder = piece.value("order", 0.f);
    out.vertices.assign(count, rest);
    out.opacity.assign(count, restOpacity);
    out.order.assign(count, restOrder);
    const auto forms = piece.find("forms");
    if (forms != piece.end() && forms->is_array())
    {
        for (std::size_t f = 0; f < forms->size() && f < count; ++f)
        {
            const auto& form = (*forms)[f];
            if (!form.is_object())
            {
                continue;
            }
            std::vector<float> values;
            if (form.contains("vertices") && numbers(form["vertices"], values) && values.size() == rest.size())
            {
                out.vertices[f] = values;
            }
            out.opacity[f] = form.value("opacity", restOpacity);
            out.order[f] = form.value("order", restOrder);
        }
    }
    return true;
}

std::vector<float> formVerticesOf(const Json& piece)
{
    std::vector<float> out;
    numbers(piece.value("vertices", Json::array()), out);
    return out;
}

void writeForms(Json& piece, const PieceForms& forms)
{
    if (forms.parameters.empty())
    {
        piece.erase("keys");
        piece.erase("forms");
        if (!forms.vertices.empty())
        {
            piece["vertices"] = floats(forms.vertices[0]);
            piece["opacity"] = forms.opacity[0];
            piece["order"] = forms.order[0];
        }
        return;
    }
    Json points = Json::array();
    for (const std::vector<float>& values : forms.points)
    {
        points.push_back(floats(values));
    }
    piece["keys"] = {{"parameters", forms.parameters}, {"points", points}};
    Json written = Json::array();
    for (std::size_t f = 0; f < forms.vertices.size(); ++f)
    {
        written.push_back({{"vertices", floats(forms.vertices[f])}, {"opacity", forms.opacity[f]}, {"order", forms.order[f]}});
    }
    piece["forms"] = written;
}

// A piece's layers (PuppetAsset.h, PuppetLayer) for a new mesh: each new vertex moves as
// the old one at nearest[v] did. With no nearest, the layers keep their keys and stop
// moving the vertices.
void remapLayers(Json& piece, const std::vector<std::size_t>* nearest)
{
    const auto layers = piece.find("layers");
    if (layers == piece.end() || !layers->is_array())
    {
        return;
    }
    for (Json& layer : *layers)
    {
        if (!layer.is_object() || !layer.contains("forms") || !layer["forms"].is_array())
        {
            continue;
        }
        for (Json& form : layer["forms"])
        {
            std::vector<float> old;
            if (!form.is_object() || !form.contains("offsets") || !numbers(form["offsets"], old))
            {
                continue;
            }
            if (!nearest)
            {
                form.erase("offsets");
                continue;
            }
            std::vector<float> moved(nearest->size() * 2, 0.f);
            for (std::size_t v = 0; v < nearest->size(); ++v)
            {
                const std::size_t from = (*nearest)[v];
                if (from * 2 + 1 < old.size())
                {
                    moved[v * 2] = old[from * 2];
                    moved[v * 2 + 1] = old[from * 2 + 1];
                }
            }
            form["offsets"] = floats(moved);
        }
    }
}

// Where a value is between the keys of one parameter: the two keys and how far to the second.
void between(const std::vector<float>& points, float value, int& low, int& high, float& along)
{
    low = high = 0;
    along = 0.f;
    if (points.size() < 2 || value <= points.front())
    {
        return;
    }
    if (value >= points.back())
    {
        low = high = static_cast<int>(points.size()) - 1;
        return;
    }
    for (std::size_t i = 0; i + 1 < points.size(); ++i)
    {
        if (value >= points[i] && value <= points[i + 1])
        {
            low = static_cast<int>(i);
            high = low + 1;
            along = points[i + 1] > points[i] ? (value - points[i]) / (points[i + 1] - points[i]) : 0.f;
            return;
        }
    }
}

// The piece as its forms make it for some values of its parameters (the engine's blend).
void sample(
    const PieceForms& forms, const std::map<std::string, float>& values, std::vector<float>& vertices, float& opacity, float& order)
{
    struct Part
    {
        int form = 0;
        float weight = 1.f;
    };
    std::vector<Part> parts{{0, 1.f}};
    int stride = 1;
    for (std::size_t p = 0; p < forms.parameters.size(); ++p)
    {
        const auto found = values.find(forms.parameters[p]);
        int low = 0;
        int high = 0;
        float along = 0.f;
        between(forms.points[p], found != values.end() ? found->second : 0.f, low, high, along);
        std::vector<Part> next;
        for (const Part& part : parts)
        {
            next.push_back({part.form + low * stride, part.weight * (1.f - along)});
            if (along > 0.f)
            {
                next.push_back({part.form + high * stride, part.weight * along});
            }
        }
        parts = std::move(next);
        stride *= static_cast<int>(forms.points[p].size());
    }
    vertices.assign(forms.vertices[0].size(), 0.f);
    opacity = 0.f;
    order = 0.f;
    for (const Part& part : parts)
    {
        const std::size_t f = static_cast<std::size_t>(part.form);
        opacity += forms.opacity[f] * part.weight;
        order += forms.order[f] * part.weight;
        for (std::size_t i = 0; i < vertices.size(); ++i)
        {
            vertices[i] += forms.vertices[f][i] * part.weight;
        }
    }
}

bool shows(const PuppetAtlas& atlas, const float region[4], float dx, float dy, float x, float y)
{
    if (x < region[0] || y < region[1] || x >= region[0] + region[2] || y >= region[1] + region[3])
    {
        return false;
    }
    const int ax = static_cast<int>(std::floor(x + dx));
    const int ay = static_cast<int>(std::floor(y + dy));
    if (ax < 0 || ay < 0 || ax >= atlas.width || ay >= atlas.height)
    {
        return false;
    }
    return atlas.rgba[(static_cast<std::size_t>(ay) * static_cast<std::size_t>(atlas.width) + static_cast<std::size_t>(ax)) * 4 + 3] > 8;
}

// The triangles between points, none of them with a point inside the circle through its
// corners (Bowyer and Watson's way). x, y for each point. Empty when they are all in a line.
std::vector<std::uint32_t> triangulate(const std::vector<float>& points)
{
    const std::size_t count = points.size() / 2;
    std::vector<double> x(count + 3);
    std::vector<double> y(count + 3);
    double low[2] = {1.0e30, 1.0e30};
    double high[2] = {-1.0e30, -1.0e30};
    for (std::size_t i = 0; i < count; ++i)
    {
        x[i] = points[i * 2];
        y[i] = points[i * 2 + 1];
        low[0] = std::min(low[0], x[i]);
        low[1] = std::min(low[1], y[i]);
        high[0] = std::max(high[0], x[i]);
        high[1] = std::max(high[1], y[i]);
    }
    const double span = std::max(std::max(high[0] - low[0], high[1] - low[1]), 1.0);
    const double middle[2] = {(low[0] + high[0]) * 0.5, (low[1] + high[1]) * 0.5};
    // A triangle around them all.
    x[count] = middle[0] - 20.0 * span;
    y[count] = middle[1] - span;
    x[count + 1] = middle[0];
    y[count + 1] = middle[1] + 20.0 * span;
    x[count + 2] = middle[0] + 20.0 * span;
    y[count + 2] = middle[1] - span;
    struct Triangle
    {
        std::size_t a, b, c;
    };
    std::vector<Triangle> triangles{{count, count + 1, count + 2}};
    const auto inside = [&](const Triangle& t, std::size_t p) {
        const double ax = x[t.a] - x[p];
        const double ay = y[t.a] - y[p];
        const double bx = x[t.b] - x[p];
        const double by = y[t.b] - y[p];
        const double cx = x[t.c] - x[p];
        const double cy = y[t.c] - y[p];
        const double det = (ax * ax + ay * ay) * (bx * cy - cx * by) - (bx * bx + by * by) * (ax * cy - cx * ay) +
                           (cx * cx + cy * cy) * (ax * by - bx * ay);
        const double turn = (x[t.b] - x[t.a]) * (y[t.c] - y[t.a]) - (x[t.c] - x[t.a]) * (y[t.b] - y[t.a]);
        return turn > 0.0 ? det > 0.0 : det < 0.0;
    };
    for (std::size_t p = 0; p < count; ++p)
    {
        std::vector<std::pair<std::size_t, std::size_t>> edges;
        std::vector<Triangle> kept;
        for (const Triangle& t : triangles)
        {
            if (!inside(t, p))
            {
                kept.push_back(t);
                continue;
            }
            edges.push_back({t.a, t.b});
            edges.push_back({t.b, t.c});
            edges.push_back({t.c, t.a});
        }
        for (std::size_t e = 0; e < edges.size(); ++e)
        {
            bool shared = false;
            for (std::size_t other = 0; other < edges.size(); ++other)
            {
                shared = shared || (other != e && edges[other].first == edges[e].second && edges[other].second == edges[e].first) ||
                         (other != e && edges[other] == edges[e]);
            }
            if (!shared)
            {
                kept.push_back({edges[e].first, edges[e].second, p});
            }
        }
        triangles = std::move(kept);
    }
    std::vector<std::uint32_t> indices;
    for (const Triangle& t : triangles)
    {
        if (t.a >= count || t.b >= count || t.c >= count)
        {
            continue;
        }
        const double turn = (x[t.b] - x[t.a]) * (y[t.c] - y[t.a]) - (x[t.c] - x[t.a]) * (y[t.b] - y[t.a]);
        if (std::abs(turn) < 1.0e-6)
        {
            continue;
        }
        // The way the cells' triangles go round.
        indices.push_back(static_cast<std::uint32_t>(t.a));
        indices.push_back(static_cast<std::uint32_t>(turn > 0.0 ? t.b : t.c));
        indices.push_back(static_cast<std::uint32_t>(turn > 0.0 ? t.c : t.b));
    }
    return indices;
}

} // namespace

bool loadPuppetAtlas(const std::filesystem::path& projectDir, const Json& puppet, PuppetAtlas& atlas, std::string& error)
{
    atlas = {};
    const std::string file = puppet.is_object() ? puppet.value("texture", "") : std::string();
    if (file.empty())
    {
        error = "the puppet names no texture";
        return false;
    }
    mh::Image image;
    if (!mh::loadImage(projectDir / mh::pathFromUtf8(file), image, mh::ColorSpace::sRGB) || image.empty())
    {
        error = "could not read the atlas " + file;
        return false;
    }
    atlas.width = image.width;
    atlas.height = image.height;
    atlas.rgba = std::move(image.pixels);
    return true;
}

bool loadPuppetFile(const std::filesystem::path& path, Json& puppet, std::string& error)
{
    std::ifstream in(path, std::ios::binary);
    if (!in)
    {
        error = "could not open the puppet file";
        return false;
    }
    std::stringstream text;
    text << in.rdbuf();
    Json read = Json::parse(text.str(), nullptr, false);
    if (read.is_discarded() || !read.is_object())
    {
        error = "the puppet file is not JSON";
        return false;
    }
    if (!reads(read, error))
    {
        return false;
    }
    puppet = std::move(read);
    return true;
}

bool savePuppetFile(const std::filesystem::path& path, const Json& puppet, std::string& error)
{
    if (!reads(puppet, error))
    {
        return false;
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << puppet.dump(1);
    out.close();
    if (!out)
    {
        error = "could not write the puppet file";
        return false;
    }
    mh::PuppetAsset::forget(path);
    return true;
}

int findPuppetPiece(const Json& puppet, const std::string& name)
{
    const auto pieces = puppet.find("pieces");
    if (pieces == puppet.end() || !pieces->is_array())
    {
        return -1;
    }
    for (std::size_t p = 0; p < pieces->size(); ++p)
    {
        if ((*pieces)[p].is_object() && (*pieces)[p].value("name", "") == name)
        {
            return static_cast<int>(p);
        }
    }
    return -1;
}

void puppetPieceRegion(const Json& piece, const PuppetAtlas& atlas, float region[4], float& dx, float& dy)
{
    std::vector<float> vertices;
    std::vector<float> uvs;
    region[0] = region[1] = 0.f;
    region[2] = region[3] = 1.f;
    dx = dy = 0.f;
    if (!piece.contains("vertices") || !numbers(piece["vertices"], vertices) || !piece.contains("uvs") ||
        !numbers(piece["uvs"], uvs) || vertices.size() < 2 || uvs.size() < 2)
    {
        return;
    }
    dx = std::round(uvs[0] * static_cast<float>(atlas.width) - vertices[0]);
    dy = std::round(uvs[1] * static_cast<float>(atlas.height) - vertices[1]);
    std::vector<float> stored;
    if (piece.contains("region") && numbers(piece["region"], stored) && stored.size() == 4 && stored[2] > 0.f && stored[3] > 0.f)
    {
        std::copy(stored.begin(), stored.end(), region);
        return;
    }
    float low[2] = {vertices[0], vertices[1]};
    float high[2] = {vertices[0], vertices[1]};
    for (std::size_t i = 0; i + 1 < vertices.size(); i += 2)
    {
        low[0] = std::min(low[0], vertices[i]);
        low[1] = std::min(low[1], vertices[i + 1]);
        high[0] = std::max(high[0], vertices[i]);
        high[1] = std::max(high[1], vertices[i + 1]);
    }
    region[0] = low[0];
    region[1] = low[1];
    region[2] = std::max(1.f, high[0] - low[0]);
    region[3] = std::max(1.f, high[1] - low[1]);
}

int puppetCellMesh(
    const PuppetAtlas& atlas, const float region[4], float dx, float dy, int cell, Json& vertices, Json& uvs, Json& indices)
{
    vertices = Json::array();
    uvs = Json::array();
    indices = Json::array();
    const int width = std::max(1, static_cast<int>(std::lround(region[2])));
    const int height = std::max(1, static_cast<int>(std::lround(region[3])));
    if (cell <= 0)
    {
        // About eight along its longer side and no smaller than 24 pixels.
        cell = std::max(24, (std::max(width, height) + 7) / 8);
    }
    cell = std::max(cell, 4);
    const int columns = std::max(1, (width + cell - 1) / cell);
    const int rows = std::max(1, (height + cell - 1) / cell);
    std::vector<int> vertexOf(static_cast<std::size_t>(columns + 1) * static_cast<std::size_t>(rows + 1), -1);
    int vertexCount = 0;
    const auto corner = [&](int column, int row) {
        int& index = vertexOf[static_cast<std::size_t>(row) * static_cast<std::size_t>(columns + 1) + static_cast<std::size_t>(column)];
        if (index < 0)
        {
            index = vertexCount++;
            const float x = region[0] + static_cast<float>(width) * static_cast<float>(column) / static_cast<float>(columns);
            const float y = region[1] + static_cast<float>(height) * static_cast<float>(row) / static_cast<float>(rows);
            vertices.push_back(x);
            vertices.push_back(y);
            uvs.push_back((x + dx) / static_cast<float>(atlas.width));
            uvs.push_back((y + dy) / static_cast<float>(atlas.height));
        }
        return index;
    };
    int triangles = 0;
    for (int row = 0; row < rows; ++row)
    {
        for (int column = 0; column < columns; ++column)
        {
            const int x0 = width * column / columns;
            const int x1 = width * (column + 1) / columns;
            const int y0 = height * row / rows;
            const int y1 = height * (row + 1) / rows;
            bool any = false;
            for (int y = y0; y < y1 && !any; ++y)
            {
                for (int x = x0; x < x1 && !any; ++x)
                {
                    any = shows(atlas, region, dx, dy, region[0] + static_cast<float>(x) + 0.5f, region[1] + static_cast<float>(y) + 0.5f);
                }
            }
            if (!any)
            {
                continue;
            }
            const int a = corner(column, row);
            const int b = corner(column + 1, row);
            const int c = corner(column + 1, row + 1);
            const int d = corner(column, row + 1);
            for (int index : {a, b, c, a, c, d})
            {
                indices.push_back(index);
            }
            triangles += 2;
        }
    }
    return triangles;
}

bool puppetSetParameter(Json& puppet, const std::string& name, float minimum, float maximum, float rest, std::string& error)
{
    if (name.empty())
    {
        error = "a parameter needs a name";
        return false;
    }
    if (!(maximum > minimum) || !std::isfinite(minimum) || !std::isfinite(maximum) || !std::isfinite(rest))
    {
        error = "a parameter's max must be over its min";
        return false;
    }
    Json trial = puppet;
    if (!trial.contains("parameters") || !trial["parameters"].is_array())
    {
        trial["parameters"] = Json::array();
    }
    const Json entry = {{"name", name}, {"min", minimum}, {"max", maximum}, {"rest", std::clamp(rest, minimum, maximum)}};
    bool found = false;
    for (auto& existing : trial["parameters"])
    {
        if (existing.is_object() && existing.value("name", "") == name)
        {
            existing = entry;
            found = true;
        }
    }
    if (!found)
    {
        trial["parameters"].push_back(entry);
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetRemoveParameter(Json& puppet, const std::string& name, std::string& error)
{
    if (!hasParameter(puppet, name))
    {
        error = "there is no parameter '" + name + "'";
        return false;
    }
    const auto uses = [&](const Json& list, const char* what) {
        if (!list.is_array())
        {
            return false;
        }
        for (const auto& entry : list)
        {
            const auto keys = entry.find("keys");
            if (keys == entry.end() || !keys->is_object() || !keys->contains("parameters"))
            {
                continue;
            }
            for (const auto& parameter : (*keys)["parameters"])
            {
                if (parameter.is_string() && parameter.get<std::string>() == name)
                {
                    error = std::string("the ") + what + " '" + entry.value("name", "") + "' has keys on '" + name + "'";
                    return true;
                }
            }
        }
        return false;
    };
    if (uses(puppet.value("pieces", Json::array()), "piece") || uses(puppet.value("deformers", Json::array()), "deformer"))
    {
        return false;
    }
    for (const auto& expression : puppet.value("expressions", Json::array()))
    {
        for (const auto& entry : expression.value("entries", Json::array()))
        {
            if (entry.is_object() && entry.value("parameter", "") == name)
            {
                error = "the expression '" + expression.value("name", "") + "' uses '" + name + "'";
                return false;
            }
        }
    }
    Json trial = puppet;
    Json kept = Json::array();
    for (const auto& entry : trial["parameters"])
    {
        if (!entry.is_object() || entry.value("name", "") != name)
        {
            kept.push_back(entry);
        }
    }
    trial["parameters"] = kept;
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetRemeshPiece(Json& puppet, const PuppetAtlas& atlas, const std::string& pieceName, int cell, std::string& error)
{
    Json trial = puppet;
    Json* piece = pieceOf(trial, pieceName, error);
    if (!piece)
    {
        return false;
    }
    if (piece->contains("shape"))
    {
        error = "'" + pieceName + "' is a shape, with no picture to make a mesh of: setShape changes its points";
        return false;
    }
    if (atlas.rgba.empty())
    {
        error = "the atlas is not read";
        return false;
    }
    PieceForms forms;
    if (!readForms(*piece, forms, error))
    {
        return false;
    }
    float region[4];
    float dx = 0.f;
    float dy = 0.f;
    puppetPieceRegion(*piece, atlas, region, dx, dy);
    Json vertices;
    Json uvs;
    Json indices;
    if (puppetCellMesh(atlas, region, dx, dy, cell, vertices, uvs, indices) == 0)
    {
        error = "the piece shows nothing to put a mesh on";
        return false;
    }
    (*piece)["region"] = {region[0], region[1], region[2], region[3]};
    (*piece)["vertices"] = vertices;
    (*piece)["uvs"] = uvs;
    (*piece)["indices"] = indices;
    // The forms were of the old vertices: back to the new mesh at rest, each with its
    // opacity and its order.
    std::vector<float> rest;
    numbers(vertices, rest);
    for (std::vector<float>& form : forms.vertices)
    {
        form = rest;
    }
    writeForms(*piece, forms);
    remapLayers(*piece, nullptr);
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetPieceVertices(
    Json& puppet, const PuppetAtlas* atlas, const std::string& pieceName, const std::vector<float>& given, std::string& error)
{
    Json trial = puppet;
    Json* piece = pieceOf(trial, pieceName, error);
    if (!piece)
    {
        return false;
    }
    if (piece->contains("shape"))
    {
        error = "'" + pieceName + "' is a shape: setShape changes its points";
        return false;
    }
    if (given.size() < 6 || given.size() % 2 != 0)
    {
        error = "a mesh needs three vertices or more, x and y for each";
        return false;
    }
    for (std::size_t i = 0; i + 1 < given.size(); i += 2)
    {
        if (!std::isfinite(given[i]) || !std::isfinite(given[i + 1]))
        {
            error = "a vertex is not a number";
            return false;
        }
        for (std::size_t other = 0; other < i; other += 2)
        {
            if (std::abs(given[i] - given[other]) < 0.01f && std::abs(given[i + 1] - given[other + 1]) < 0.01f)
            {
                error = "two vertices are in the same place";
                return false;
            }
        }
    }
    PieceForms forms;
    if (!readForms(*piece, forms, error))
    {
        return false;
    }
    const bool useAtlas = atlas && !atlas->rgba.empty();
    float region[4] = {0.f, 0.f, 1.f, 1.f};
    float dx = 0.f;
    float dy = 0.f;
    std::vector<float> oldUvs;
    std::vector<float> oldRest;
    numbers((*piece)["vertices"], oldRest);
    numbers((*piece)["uvs"], oldUvs);
    float atlasSize[2] = {1.f, 1.f};
    if (useAtlas)
    {
        puppetPieceRegion(*piece, *atlas, region, dx, dy);
        atlasSize[0] = static_cast<float>(atlas->width);
        atlasSize[1] = static_cast<float>(atlas->height);
    }
    std::vector<std::uint32_t> all = triangulate(given);
    std::vector<std::uint32_t> indices;
    for (std::size_t t = 0; t + 2 < all.size(); t += 3)
    {
        if (useAtlas)
        {
            // Looked at in many places across it: a triangle that only touches the picture
            // at a corner still carries that corner.
            const float* a = &given[all[t] * 2];
            const float* b = &given[all[t + 1] * 2];
            const float* c = &given[all[t + 2] * 2];
            bool any = false;
            constexpr int kSteps = 8;
            for (int i = 0; i <= kSteps && !any; ++i)
            {
                for (int j = 0; i + j <= kSteps && !any; ++j)
                {
                    const float u = (static_cast<float>(i) + 0.33f) / (static_cast<float>(kSteps) + 1.f);
                    const float v = (static_cast<float>(j) + 0.33f) / (static_cast<float>(kSteps) + 1.f);
                    const float w = 1.f - u - v;
                    any = w >= 0.f && shows(*atlas, region, dx, dy, a[0] * u + b[0] * v + c[0] * w, a[1] * u + b[1] * v + c[1] * w);
                }
            }
            if (!any)
            {
                continue;
            }
        }
        indices.insert(indices.end(), all.begin() + static_cast<std::ptrdiff_t>(t), all.begin() + static_cast<std::ptrdiff_t>(t) + 3);
    }
    if (indices.empty())
    {
        error = "those vertices make no triangle over the piece's picture";
        return false;
    }
    // A vertex that is a corner of no triangle (it is off the picture) is left out: the
    // engine has nothing to draw it with.
    std::vector<int> placeOf(given.size() / 2, -1);
    std::vector<float> vertices;
    for (std::uint32_t& index : indices)
    {
        if (placeOf[index] < 0)
        {
            placeOf[index] = static_cast<int>(vertices.size() / 2);
            vertices.push_back(given[index * 2]);
            vertices.push_back(given[index * 2 + 1]);
        }
        index = static_cast<std::uint32_t>(placeOf[index]);
    }
    // The uvs: with an atlas, where the point is on it; with none, the old mesh's nearest.
    std::vector<float> uvs(vertices.size(), 0.f);
    std::vector<std::size_t> nearest(vertices.size() / 2, 0);
    for (std::size_t v = 0; v < vertices.size() / 2; ++v)
    {
        float best = 1.0e30f;
        for (std::size_t old = 0; old < oldRest.size() / 2; ++old)
        {
            const float ax = vertices[v * 2] - oldRest[old * 2];
            const float ay = vertices[v * 2 + 1] - oldRest[old * 2 + 1];
            if (ax * ax + ay * ay < best)
            {
                best = ax * ax + ay * ay;
                nearest[v] = old;
            }
        }
        if (useAtlas)
        {
            uvs[v * 2] = (vertices[v * 2] + dx) / atlasSize[0];
            uvs[v * 2 + 1] = (vertices[v * 2 + 1] + dy) / atlasSize[1];
        }
        else if (nearest[v] * 2 + 1 < oldUvs.size())
        {
            uvs[v * 2] = oldUvs[nearest[v] * 2];
            uvs[v * 2 + 1] = oldUvs[nearest[v] * 2 + 1];
        }
    }
    // The forms: each vertex does what the nearest one of the old mesh did.
    PieceForms moved = forms;
    for (std::size_t f = 0; f < forms.vertices.size(); ++f)
    {
        moved.vertices[f] = vertices;
        for (std::size_t v = 0; v < vertices.size() / 2; ++v)
        {
            const std::size_t old = nearest[v];
            if (old * 2 + 1 < oldRest.size())
            {
                moved.vertices[f][v * 2] += forms.vertices[f][old * 2] - oldRest[old * 2];
                moved.vertices[f][v * 2 + 1] += forms.vertices[f][old * 2 + 1] - oldRest[old * 2 + 1];
            }
        }
    }
    remapLayers(*piece, &nearest);
    (*piece)["vertices"] = floats(vertices);
    (*piece)["uvs"] = floats(uvs);
    Json written = Json::array();
    for (std::uint32_t index : indices)
    {
        written.push_back(index);
    }
    (*piece)["indices"] = written;
    if (useAtlas)
    {
        (*piece)["region"] = {region[0], region[1], region[2], region[3]};
    }
    if (moved.parameters.empty())
    {
        moved.vertices[0] = vertices;
    }
    writeForms(*piece, moved);
    // With keys the mesh at rest is the file's "vertices"; writeForms leaves it.
    (*piece)["vertices"] = floats(vertices);
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetPieceKeys(
    Json& puppet, const std::string& pieceName, const std::vector<std::string>& parameters,
    const std::vector<std::vector<float>>& points, std::string& error)
{
    Json trial = puppet;
    Json* piece = pieceOf(trial, pieceName, error);
    if (!piece)
    {
        return false;
    }
    if (parameters.size() > 2 || parameters.size() != points.size())
    {
        error = "keys are on none, one or two parameters, with the values of each";
        return false;
    }
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        if (!hasParameter(puppet, parameters[p]))
        {
            error = "there is no parameter '" + parameters[p] + "'";
            return false;
        }
        if (p == 1 && parameters[0] == parameters[1])
        {
            error = "the two parameters of the keys are the same";
            return false;
        }
        if (points[p].empty())
        {
            error = "'" + parameters[p] + "' has no key values";
            return false;
        }
        for (std::size_t i = 0; i < points[p].size(); ++i)
        {
            if (!std::isfinite(points[p][i]) || (i > 0 && !(points[p][i] > points[p][i - 1])))
            {
                error = "the key values of '" + parameters[p] + "' must go up";
                return false;
            }
        }
    }
    PieceForms old;
    if (!readForms(*piece, old, error))
    {
        return false;
    }
    PieceForms made;
    made.parameters = parameters;
    made.points = points;
    std::size_t count = 1;
    for (const std::vector<float>& values : points)
    {
        count *= values.size();
    }
    const std::size_t first = points.empty() ? 1 : points[0].size();
    for (std::size_t f = 0; f < count; ++f)
    {
        // Where the piece was at this key: the old parameters that are kept at the key's
        // value, the ones let go at their rest.
        std::map<std::string, float> values;
        for (const std::string& parameter : old.parameters)
        {
            values[parameter] = restOf(puppet, parameter);
        }
        if (!parameters.empty())
        {
            values[parameters[0]] = points[0][f % first];
        }
        if (parameters.size() > 1)
        {
            values[parameters[1]] = points[1][f / first];
        }
        std::vector<float> vertices;
        float opacity = 1.f;
        float order = 0.f;
        sample(old, values, vertices, opacity, order);
        made.vertices.push_back(std::move(vertices));
        made.opacity.push_back(opacity);
        made.order.push_back(order);
    }
    // The mesh at rest stays the file's.
    const Json rest = (*piece)["vertices"];
    writeForms(*piece, made);
    if (!parameters.empty())
    {
        (*piece)["vertices"] = rest;
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetPieceForm(
    Json& puppet, const std::string& pieceName, int form, const std::vector<float>* vertices, const float* opacity,
    const float* order, std::string& error)
{
    Json trial = puppet;
    Json* piece = pieceOf(trial, pieceName, error);
    if (!piece)
    {
        return false;
    }
    PieceForms forms;
    if (!readForms(*piece, forms, error))
    {
        return false;
    }
    if (form < 0 || form >= static_cast<int>(forms.vertices.size()))
    {
        error = "the piece has " + std::to_string(forms.vertices.size()) + " form(s)";
        return false;
    }
    const std::size_t f = static_cast<std::size_t>(form);
    if (vertices)
    {
        if (vertices->size() != forms.vertices[f].size())
        {
            error = "a form has as many vertices as the piece: " + std::to_string(forms.vertices[f].size() / 2);
            return false;
        }
        for (float value : *vertices)
        {
            if (!std::isfinite(value))
            {
                error = "a vertex is not a number";
                return false;
            }
        }
        forms.vertices[f] = *vertices;
    }
    if (opacity)
    {
        forms.opacity[f] = std::clamp(*opacity, 0.f, 1.f);
    }
    if (order)
    {
        forms.order[f] = *order;
    }
    const Json rest = (*piece)["vertices"];
    writeForms(*piece, forms);
    if (!forms.parameters.empty())
    {
        // With keys the mesh at rest is not a form: it stays.
        (*piece)["vertices"] = rest;
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

namespace
{

Json* deformerOf(Json& puppet, const std::string& name, std::string& error)
{
    const int index = findPuppetDeformer(puppet, name);
    if (index < 0)
    {
        error = "there is no deformer '" + name + "'";
        return nullptr;
    }
    return &puppet["deformers"][static_cast<std::size_t>(index)];
}

// A deformer's keys and forms, all of them written out. A form is pivot x, pivot y, angle,
// scale, then a warp's points.
struct DeformerForms
{
    bool warp = false;
    std::vector<std::string> parameters;
    std::vector<std::vector<float>> points;
    std::vector<std::vector<float>> forms;
};

std::vector<float> restGrid(const Json& deformer)
{
    std::vector<float> grid;
    std::vector<float> bounds;
    if (!deformer.contains("bounds") || !numbers(deformer["bounds"], bounds) || bounds.size() != 4)
    {
        return grid;
    }
    const int columns = std::clamp(deformer.value("columns", 1), 1, 64);
    const int rows = std::clamp(deformer.value("rows", 1), 1, 64);
    for (int row = 0; row <= rows; ++row)
    {
        for (int column = 0; column <= columns; ++column)
        {
            grid.push_back(bounds[0] + bounds[2] * static_cast<float>(column) / static_cast<float>(columns));
            grid.push_back(bounds[1] + bounds[3] * static_cast<float>(row) / static_cast<float>(rows));
        }
    }
    return grid;
}

bool readDeformerForms(const Json& deformer, DeformerForms& out, std::string& error)
{
    out = {};
    out.warp = deformer.value("type", "rotation") == "warp";
    std::size_t count = 1;
    const auto keys = deformer.find("keys");
    if (keys != deformer.end() && keys->is_object() && keys->contains("parameters") && (*keys)["parameters"].is_array())
    {
        const auto& points = keys->contains("points") ? (*keys)["points"] : Json::array();
        for (std::size_t p = 0; p < (*keys)["parameters"].size(); ++p)
        {
            std::vector<float> values;
            if (!(*keys)["parameters"][p].is_string() || p >= points.size() || !numbers(points[p], values) || values.empty())
            {
                error = "the deformer's keys are not read";
                return false;
            }
            out.parameters.push_back((*keys)["parameters"][p].get<std::string>());
            out.points.push_back(values);
            count *= values.size();
        }
    }
    std::vector<float> rest{0.f, 0.f, 0.f, 1.f};
    std::vector<float> pivot;
    if (deformer.contains("pivot") && numbers(deformer["pivot"], pivot) && pivot.size() == 2)
    {
        rest[0] = pivot[0];
        rest[1] = pivot[1];
    }
    const std::vector<float> grid = out.warp ? restGrid(deformer) : std::vector<float>();
    rest.insert(rest.end(), grid.begin(), grid.end());
    out.forms.assign(count, rest);
    const auto forms = deformer.find("forms");
    if (forms != deformer.end() && forms->is_array())
    {
        for (std::size_t f = 0; f < forms->size() && f < count; ++f)
        {
            const auto& form = (*forms)[f];
            if (!form.is_object())
            {
                continue;
            }
            std::vector<float> values;
            if (form.contains("pivot") && numbers(form["pivot"], values) && values.size() == 2)
            {
                out.forms[f][0] = values[0];
                out.forms[f][1] = values[1];
            }
            out.forms[f][2] = form.value("angle", 0.f);
            out.forms[f][3] = form.value("scale", 1.f);
            if (form.contains("points") && numbers(form["points"], values) && values.size() == grid.size())
            {
                std::copy(values.begin(), values.end(), out.forms[f].begin() + 4);
            }
        }
    }
    return true;
}

void writeDeformerForms(Json& deformer, const DeformerForms& forms)
{
    const auto written = [&](const std::vector<float>& form) {
        Json out = {{"pivot", {form[0], form[1]}}, {"angle", form[2]}, {"scale", form[3]}};
        if (forms.warp)
        {
            out = Json::object();
            out["points"] = floats(std::vector<float>(form.begin() + 4, form.end()));
        }
        return out;
    };
    Json list = Json::array();
    for (const std::vector<float>& form : forms.forms)
    {
        list.push_back(written(form));
    }
    deformer["forms"] = list;
    if (forms.parameters.empty())
    {
        deformer.erase("keys");
        return;
    }
    Json points = Json::array();
    for (const std::vector<float>& values : forms.points)
    {
        points.push_back(floats(values));
    }
    deformer["keys"] = {{"parameters", forms.parameters}, {"points", points}};
}

// Rows of numbers blended across keys, as the engine blends forms.
std::vector<float> blendRows(
    const std::vector<std::string>& parameters, const std::vector<std::vector<float>>& points,
    const std::vector<std::vector<float>>& rows, const std::map<std::string, float>& values)
{
    struct Part
    {
        int form = 0;
        float weight = 1.f;
    };
    std::vector<Part> parts{{0, 1.f}};
    int stride = 1;
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        const auto found = values.find(parameters[p]);
        int low = 0;
        int high = 0;
        float along = 0.f;
        between(points[p], found != values.end() ? found->second : 0.f, low, high, along);
        std::vector<Part> next;
        for (const Part& part : parts)
        {
            next.push_back({part.form + low * stride, part.weight * (1.f - along)});
            if (along > 0.f)
            {
                next.push_back({part.form + high * stride, part.weight * along});
            }
        }
        parts = std::move(next);
        stride *= static_cast<int>(points[p].size());
    }
    std::vector<float> out(rows[0].size(), 0.f);
    for (const Part& part : parts)
    {
        for (std::size_t i = 0; i < out.size(); ++i)
        {
            out[i] += rows[static_cast<std::size_t>(part.form)][i] * part.weight;
        }
    }
    return out;
}

bool keysAreGood(
    const Json& puppet, const std::vector<std::string>& parameters, const std::vector<std::vector<float>>& points, std::string& error)
{
    if (parameters.size() > 2 || parameters.size() != points.size())
    {
        error = "keys are on none, one or two parameters, with the values of each";
        return false;
    }
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        if (!hasParameter(puppet, parameters[p]))
        {
            error = "there is no parameter '" + parameters[p] + "'";
            return false;
        }
        if (p == 1 && parameters[0] == parameters[1])
        {
            error = "the two parameters of the keys are the same";
            return false;
        }
        if (points[p].empty())
        {
            error = "'" + parameters[p] + "' has no key values";
            return false;
        }
        for (std::size_t i = 0; i < points[p].size(); ++i)
        {
            if (!std::isfinite(points[p][i]) || (i > 0 && !(points[p][i] > points[p][i - 1])))
            {
                error = "the key values of '" + parameters[p] + "' must go up";
                return false;
            }
        }
    }
    return true;
}

// The deformers in an order the engine reads: each after the one it hangs from. False
// when one hangs, through others, from itself.
bool orderDeformers(Json& puppet, std::string& error)
{
    if (!puppet.contains("deformers") || !puppet["deformers"].is_array())
    {
        return true;
    }
    const Json list = puppet["deformers"];
    std::vector<bool> placed(list.size(), false);
    std::set<std::string> names;
    Json ordered = Json::array();
    for (std::size_t round = 0; round < list.size() && ordered.size() < list.size(); ++round)
    {
        for (std::size_t d = 0; d < list.size(); ++d)
        {
            const std::string parent = list[d].value("parent", "");
            if (!placed[d] && (parent.empty() || names.count(parent) != 0))
            {
                placed[d] = true;
                names.insert(list[d].value("name", ""));
                ordered.push_back(list[d]);
            }
        }
    }
    if (ordered.size() != list.size())
    {
        error = "a deformer would hang from itself, or from one that is not there";
        return false;
    }
    puppet["deformers"] = ordered;
    return true;
}

} // namespace

int findPuppetDeformer(const Json& puppet, const std::string& name)
{
    const auto deformers = puppet.find("deformers");
    if (deformers == puppet.end() || !deformers->is_array())
    {
        return -1;
    }
    for (std::size_t d = 0; d < deformers->size(); ++d)
    {
        if ((*deformers)[d].is_object() && (*deformers)[d].value("name", "") == name)
        {
            return static_cast<int>(d);
        }
    }
    return -1;
}

bool puppetAddDeformer(
    Json& puppet, const std::string& name, const std::string& kind, const std::string& parent, const float pivot[2],
    const float bounds[4], int columns, int rows, std::string& error)
{
    if (name.empty())
    {
        error = "a deformer needs a name";
        return false;
    }
    if (findPuppetDeformer(puppet, name) >= 0)
    {
        error = "there is a deformer '" + name + "' already";
        return false;
    }
    if (kind != "rotation" && kind != "warp")
    {
        error = "a deformer is a rotation or a warp";
        return false;
    }
    if (!parent.empty() && findPuppetDeformer(puppet, parent) < 0)
    {
        error = "there is no deformer '" + parent + "' to hang from";
        return false;
    }
    Json trial = puppet;
    if (!trial.contains("deformers") || !trial["deformers"].is_array())
    {
        trial["deformers"] = Json::array();
    }
    Json made = {{"name", name}, {"type", kind}};
    if (!parent.empty())
    {
        made["parent"] = parent;
    }
    if (kind == "rotation")
    {
        made["pivot"] = {pivot ? pivot[0] : 0.f, pivot ? pivot[1] : 0.f};
    }
    else
    {
        if (!bounds || !(bounds[2] > 0.f) || !(bounds[3] > 0.f))
        {
            error = "a warp needs bounds: x, y, width, height";
            return false;
        }
        made["bounds"] = {bounds[0], bounds[1], bounds[2], bounds[3]};
        made["columns"] = std::clamp(columns, 1, 64);
        made["rows"] = std::clamp(rows, 1, 64);
    }
    trial["deformers"].push_back(made);
    if (!orderDeformers(trial, error) || !reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetRemoveDeformer(Json& puppet, const std::string& name, std::string& error)
{
    Json trial = puppet;
    const int index = findPuppetDeformer(trial, name);
    if (index < 0)
    {
        error = "there is no deformer '" + name + "'";
        return false;
    }
    const std::string above = trial["deformers"][static_cast<std::size_t>(index)].value("parent", "");
    for (const char* list : {"deformers", "pieces"})
    {
        if (!trial.contains(list) || !trial[list].is_array())
        {
            continue;
        }
        for (auto& entry : trial[list])
        {
            if (entry.is_object() && entry.value("parent", "") == name)
            {
                if (above.empty())
                {
                    entry.erase("parent");
                }
                else
                {
                    entry["parent"] = above;
                }
            }
        }
    }
    trial["deformers"].erase(static_cast<std::size_t>(index));
    if (!orderDeformers(trial, error) || !reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetParent(Json& puppet, bool deformer, const std::string& name, const std::string& parent, std::string& error)
{
    Json trial = puppet;
    Json* entry = deformer ? deformerOf(trial, name, error) : pieceOf(trial, name, error);
    if (!entry)
    {
        return false;
    }
    if (!parent.empty() && findPuppetDeformer(trial, parent) < 0)
    {
        error = "there is no deformer '" + parent + "' to hang from";
        return false;
    }
    if (parent.empty())
    {
        entry->erase("parent");
    }
    else
    {
        (*entry)["parent"] = parent;
    }
    if (!orderDeformers(trial, error) || !reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetDeformerRest(
    Json& puppet, const std::string& name, const float* pivot, const float* bounds, const int* columns, const int* rows,
    std::string& error)
{
    Json trial = puppet;
    Json* deformer = deformerOf(trial, name, error);
    if (!deformer)
    {
        return false;
    }
    const bool warp = deformer->value("type", "rotation") == "warp";
    if (!warp)
    {
        if (bounds || columns || rows)
        {
            error = "a rotation has a pivot, not bounds or cells";
            return false;
        }
        if (pivot)
        {
            // The hinge moves, and the forms' with it: what hangs stays where it was.
            DeformerForms forms;
            if (!readDeformerForms(*deformer, forms, error))
            {
                return false;
            }
            std::vector<float> old;
            const float before[2] = {
                deformer->contains("pivot") && numbers((*deformer)["pivot"], old) && old.size() == 2 ? old[0] : 0.f,
                old.size() == 2 ? old[1] : 0.f};
            for (std::vector<float>& form : forms.forms)
            {
                form[0] += pivot[0] - before[0];
                form[1] += pivot[1] - before[1];
            }
            (*deformer)["pivot"] = {pivot[0], pivot[1]};
            if (deformer->contains("forms") || deformer->contains("keys"))
            {
                writeDeformerForms(*deformer, forms);
            }
        }
    }
    else
    {
        if (pivot)
        {
            error = "a warp has bounds, not a pivot";
            return false;
        }
        const std::vector<float> before = restGrid(*deformer);
        DeformerForms forms;
        if (!readDeformerForms(*deformer, forms, error))
        {
            return false;
        }
        if (bounds)
        {
            if (!(bounds[2] > 0.f) || !(bounds[3] > 0.f))
            {
                error = "a warp's bounds are x, y, width, height";
                return false;
            }
            (*deformer)["bounds"] = {bounds[0], bounds[1], bounds[2], bounds[3]};
        }
        const bool cells = (columns && *columns != deformer->value("columns", 1)) || (rows && *rows != deformer->value("rows", 1));
        if (columns)
        {
            (*deformer)["columns"] = std::clamp(*columns, 1, 64);
        }
        if (rows)
        {
            (*deformer)["rows"] = std::clamp(*rows, 1, 64);
        }
        const std::vector<float> after = restGrid(*deformer);
        for (std::vector<float>& form : forms.forms)
        {
            std::vector<float> made{form[0], form[1], form[2], form[3]};
            for (std::size_t i = 0; i < after.size(); ++i)
            {
                // The same cells: each point keeps how far it was from its rest. New cells: rest.
                made.push_back(cells ? after[i] : after[i] + (form[4 + i] - before[i]));
            }
            form = made;
        }
        writeDeformerForms(*deformer, forms);
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetDeformerKeys(
    Json& puppet, const std::string& name, const std::vector<std::string>& parameters,
    const std::vector<std::vector<float>>& points, std::string& error)
{
    Json trial = puppet;
    Json* deformer = deformerOf(trial, name, error);
    if (!deformer || !keysAreGood(puppet, parameters, points, error))
    {
        return false;
    }
    DeformerForms old;
    if (!readDeformerForms(*deformer, old, error))
    {
        return false;
    }
    DeformerForms made;
    made.warp = old.warp;
    made.parameters = parameters;
    made.points = points;
    std::size_t count = 1;
    for (const std::vector<float>& values : points)
    {
        count *= values.size();
    }
    const std::size_t first = points.empty() ? 1 : points[0].size();
    for (std::size_t f = 0; f < count; ++f)
    {
        std::map<std::string, float> values;
        for (const std::string& parameter : old.parameters)
        {
            values[parameter] = restOf(puppet, parameter);
        }
        if (!parameters.empty())
        {
            values[parameters[0]] = points[0][f % first];
        }
        if (parameters.size() > 1)
        {
            values[parameters[1]] = points[1][f / first];
        }
        made.forms.push_back(blendRows(old.parameters, old.points, old.forms, values));
    }
    writeDeformerForms(*deformer, made);
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetDeformerForm(
    Json& puppet, const std::string& name, int form, const float* pivot, const float* angle, const float* scale,
    const std::vector<float>* points, std::string& error)
{
    Json trial = puppet;
    Json* deformer = deformerOf(trial, name, error);
    if (!deformer)
    {
        return false;
    }
    DeformerForms forms;
    if (!readDeformerForms(*deformer, forms, error))
    {
        return false;
    }
    if (form < 0 || form >= static_cast<int>(forms.forms.size()))
    {
        error = "the deformer has " + std::to_string(forms.forms.size()) + " form(s)";
        return false;
    }
    std::vector<float>& made = forms.forms[static_cast<std::size_t>(form)];
    if (forms.warp)
    {
        if (pivot || angle || scale)
        {
            error = "a warp's form is its points";
            return false;
        }
        if (points)
        {
            if (points->size() + 4 != made.size())
            {
                error = "the warp has " + std::to_string((made.size() - 4) / 2) + " points";
                return false;
            }
            std::copy(points->begin(), points->end(), made.begin() + 4);
        }
    }
    else
    {
        if (points)
        {
            error = "a rotation's form is its pivot, angle and scale";
            return false;
        }
        if (pivot)
        {
            made[0] = pivot[0];
            made[1] = pivot[1];
        }
        if (angle)
        {
            made[2] = *angle;
        }
        if (scale)
        {
            made[3] = *scale;
        }
    }
    for (float value : made)
    {
        if (!std::isfinite(value))
        {
            error = "a form's number is not one";
            return false;
        }
    }
    writeDeformerForms(*deformer, forms);
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetClip(Json& puppet, const std::string& pieceName, const std::vector<std::string>& clips, std::string& error)
{
    Json trial = puppet;
    Json* piece = pieceOf(trial, pieceName, error);
    if (!piece)
    {
        return false;
    }
    for (const std::string& clip : clips)
    {
        if (clip == pieceName || findPuppetPiece(trial, clip) < 0)
        {
            error = "a piece is cut to another piece: '" + clip + "' is not one";
            return false;
        }
    }
    if (clips.empty())
    {
        piece->erase("clip");
    }
    else
    {
        (*piece)["clip"] = clips;
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetExpressions(Json& puppet, const Json& expressions, std::string& error)
{
    if (!expressions.is_array())
    {
        error = "expressions are a list";
        return false;
    }
    std::set<std::string> names;
    for (const auto& expression : expressions)
    {
        const std::string name = expression.is_object() ? expression.value("name", "") : std::string();
        if (name.empty() || !expression.contains("entries") || !expression["entries"].is_array())
        {
            error = "an expression needs a name and entries";
            return false;
        }
        if (!names.insert(name).second)
        {
            error = "two expressions are called '" + name + "'";
            return false;
        }
        for (const auto& entry : expression["entries"])
        {
            const std::string parameter = entry.is_object() ? entry.value("parameter", "") : std::string();
            if (!hasParameter(puppet, parameter))
            {
                error = "the expression '" + name + "' uses '" + parameter + "', which is not a parameter";
                return false;
            }
            const std::string mode = entry.value("mode", "set");
            if (!entry.contains("value") || !entry["value"].is_number() || (mode != "set" && mode != "add" && mode != "multiply"))
            {
                error = "an entry of '" + name + "' needs a value, and a mode that is set, add or multiply";
                return false;
            }
        }
    }
    Json trial = puppet;
    trial["expressions"] = expressions;
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetSetLife(Json& puppet, const Json& life, std::string& error)
{
    if (!life.is_object())
    {
        error = "life is an object";
        return false;
    }
    Json trial = puppet;
    if (life.empty())
    {
        trial.erase("life");
    }
    else
    {
        trial["life"] = life;
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

namespace
{

bool nameFree(const Json& list, const std::string& name)
{
    if (!list.is_array())
    {
        return true;
    }
    for (const auto& entry : list)
    {
        if (entry.is_object() && entry.value("name", "") == name)
        {
            return false;
        }
    }
    return true;
}

// Every string under the key "parameter" or "output" that is name becomes to: what the
// life, expressions and keys call a parameter by.
void renameIn(Json& value, const std::string& name, const std::string& to)
{
    if (value.is_object())
    {
        for (auto it = value.begin(); it != value.end(); ++it)
        {
            if ((it.key() == "parameter" || it.key() == "output") && it->is_string() && it->get<std::string>() == name)
            {
                *it = to;
            }
            else
            {
                renameIn(*it, name, to);
            }
        }
    }
    else if (value.is_array())
    {
        for (auto& item : value)
        {
            renameIn(item, name, to);
        }
    }
}

void renameKeyParameter(Json& list, const std::string& name, const std::string& to)
{
    if (!list.is_array())
    {
        return;
    }
    for (auto& entry : list)
    {
        if (entry.is_object() && entry.contains("keys") && entry["keys"].is_object() && entry["keys"].contains("parameters"))
        {
            for (auto& parameter : entry["keys"]["parameters"])
            {
                if (parameter.is_string() && parameter.get<std::string>() == name)
                {
                    parameter = to;
                }
            }
        }
    }
}

// Takes a name out of the pieces' clips.
void unclip(Json& puppet, const std::string& name)
{
    if (!puppet.contains("pieces") || !puppet["pieces"].is_array())
    {
        return;
    }
    for (auto& piece : puppet["pieces"])
    {
        if (!piece.is_object() || !piece.contains("clip") || !piece["clip"].is_array())
        {
            continue;
        }
        Json kept = Json::array();
        for (const auto& clip : piece["clip"])
        {
            if (!clip.is_string() || clip.get<std::string>() != name)
            {
                kept.push_back(clip);
            }
        }
        if (kept.empty())
        {
            piece.erase("clip");
        }
        else
        {
            piece["clip"] = kept;
        }
    }
}

} // namespace

bool puppetRenamePiece(Json& puppet, const std::string& name, const std::string& to, std::string& error)
{
    Json trial = puppet;
    Json* piece = pieceOf(trial, name, error);
    if (!piece)
    {
        return false;
    }
    if (to.empty() || !nameFree(trial["pieces"], to))
    {
        error = to.empty() ? "a piece needs a name" : "there is a piece '" + to + "' already";
        return false;
    }
    (*piece)["name"] = to;
    for (auto& other : trial["pieces"])
    {
        if (!other.is_object() || !other.contains("clip") || !other["clip"].is_array())
        {
            continue;
        }
        for (auto& clip : other["clip"])
        {
            if (clip.is_string() && clip.get<std::string>() == name)
            {
                clip = to;
            }
        }
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetRenameDeformer(Json& puppet, const std::string& name, const std::string& to, std::string& error)
{
    Json trial = puppet;
    Json* deformer = deformerOf(trial, name, error);
    if (!deformer)
    {
        return false;
    }
    if (to.empty() || !nameFree(trial["deformers"], to))
    {
        error = to.empty() ? "a deformer needs a name" : "there is a deformer '" + to + "' already";
        return false;
    }
    (*deformer)["name"] = to;
    for (const char* list : {"deformers", "pieces"})
    {
        if (!trial.contains(list) || !trial[list].is_array())
        {
            continue;
        }
        for (auto& entry : trial[list])
        {
            if (entry.is_object() && entry.value("parent", "") == name)
            {
                entry["parent"] = to;
            }
        }
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetRenameParameter(Json& puppet, const std::string& name, const std::string& to, std::string& error)
{
    if (!hasParameter(puppet, name))
    {
        error = "there is no parameter '" + name + "'";
        return false;
    }
    if (to.empty() || hasParameter(puppet, to))
    {
        error = to.empty() ? "a parameter needs a name" : "there is a parameter '" + to + "' already";
        return false;
    }
    Json trial = puppet;
    for (auto& parameter : trial["parameters"])
    {
        if (parameter.is_object() && parameter.value("name", "") == name)
        {
            parameter["name"] = to;
        }
    }
    renameKeyParameter(trial["pieces"], name, to);
    // The layers of each piece have keys too.
    for (auto& piece : trial["pieces"])
    {
        if (piece.is_object() && piece.contains("layers"))
        {
            renameKeyParameter(piece["layers"], name, to);
        }
    }
    if (trial.contains("deformers"))
    {
        renameKeyParameter(trial["deformers"], name, to);
    }
    if (trial.contains("expressions"))
    {
        renameIn(trial["expressions"], name, to);
    }
    if (trial.contains("life"))
    {
        renameIn(trial["life"], name, to);
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetRemovePiece(Json& puppet, const std::string& name, std::string& error)
{
    Json trial = puppet;
    const int index = findPuppetPiece(trial, name);
    if (index < 0)
    {
        error = "there is no piece '" + name + "'";
        return false;
    }
    if (trial["pieces"].size() < 2)
    {
        error = "a puppet keeps one piece at least";
        return false;
    }
    trial["pieces"].erase(static_cast<std::size_t>(index));
    unclip(trial, name);
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool puppetMergeRig(Json& made, const Json& old, int atlasSize, PuppetRigMerge& merge, std::string& error)
{
    merge = {};
    // A layer of the drawing with the name of a shape of the puppet: the two cannot both be
    // kept under one name, and the shape would be lost without a word. Said before anything
    // is changed.
    for (const auto& piece : made["pieces"])
    {
        const std::string name = piece.value("name", "");
        const int at = findPuppetPiece(old, name);
        if (at >= 0 && old["pieces"][static_cast<std::size_t>(at)].contains("shape"))
        {
            error = "the drawing has a layer '" + name + "' and the puppet has a shape of that name: rename the layer, or the shape "
                    "(renamePiece), or import without keeping the rig";
            return false;
        }
    }
    // What is of the whole puppet: all of the old one's but its size, picture and pieces.
    for (auto it = old.begin(); it != old.end(); ++it)
    {
        // The white point for shapes is of the new atlas.
        if (it.key() != "width" && it.key() != "height" && it.key() != "texture" && it.key() != "pieces" && it.key() != "version" &&
            it.key() != "plain")
        {
            made[it.key()] = *it;
        }
    }
    std::set<std::string> present;
    for (auto& piece : made["pieces"])
    {
        const std::string name = piece.value("name", "");
        present.insert(name);
        const int at = findPuppetPiece(old, name);
        if (at < 0)
        {
            merge.added.push_back(name);
            continue;
        }
        const Json& before = old["pieces"][static_cast<std::size_t>(at)];
        for (const char* key : {"parent", "clip", "order", "opacity"})
        {
            if (before.contains(key))
            {
                piece[key] = before[key];
            }
        }
        // Where the new picture is in the new atlas, for the old vertices' uvs.
        std::vector<float> newRest;
        std::vector<float> newUvs;
        numbers(piece["vertices"], newRest);
        numbers(piece["uvs"], newUvs);
        const float side = static_cast<float>(std::max(atlasSize, 1));
        const float dx = std::round(newUvs[0] * side - newRest[0]);
        const float dy = std::round(newUvs[1] * side - newRest[1]);
        std::vector<float> oldRegion;
        std::vector<float> newRegion;
        numbers(before.value("region", Json::array()), oldRegion);
        numbers(piece.value("region", Json::array()), newRegion);
        bool same = oldRegion.size() == 4 && newRegion.size() == 4;
        for (std::size_t i = 0; same && i < 4; ++i)
        {
            same = std::abs(oldRegion[i] - newRegion[i]) < 0.5f;
        }
        if (same)
        {
            // The layer did not move: the old mesh, as it was made (by hand too), on the new atlas.
            std::vector<float> oldRest;
            numbers(before["vertices"], oldRest);
            std::vector<float> uvs(oldRest.size());
            for (std::size_t i = 0; i + 1 < oldRest.size(); i += 2)
            {
                uvs[i] = (oldRest[i] + dx) / side;
                uvs[i + 1] = (oldRest[i + 1] + dy) / side;
            }
            piece["vertices"] = before["vertices"];
            piece["indices"] = before["indices"];
            piece["uvs"] = floats(uvs);
            for (const char* key : {"keys", "forms"})
            {
                if (before.contains(key))
                {
                    piece[key] = before[key];
                }
            }
            merge.kept.push_back(name);
            continue;
        }
        // The layer moved or changed: its new mesh, and the old forms carried over to it.
        PieceForms forms;
        std::string ignored;
        if (!readForms(before, forms, ignored))
        {
            merge.remeshed.push_back(name);
            continue;
        }
        const std::vector<float> oldRest = forms.vertices.empty() ? std::vector<float>() : formVerticesOf(before);
        // Vertices are matched where they are in their layer's rectangle, not on the canvas: a
        // layer that moved keeps its top on its top. A move of a form grows with the layer.
        float from[4] = {0.f, 0.f, 1.f, 1.f};
        float to[4] = {0.f, 0.f, 1.f, 1.f};
        if (oldRegion.size() == 4 && newRegion.size() == 4 && oldRegion[2] > 0.f && oldRegion[3] > 0.f && newRegion[2] > 0.f &&
            newRegion[3] > 0.f)
        {
            std::copy(oldRegion.begin(), oldRegion.end(), from);
            std::copy(newRegion.begin(), newRegion.end(), to);
        }
        else
        {
            from[2] = from[3] = to[2] = to[3] = 1.f;
        }
        const float grow[2] = {to[2] / from[2], to[3] / from[3]};
        // Each new vertex's nearest old one, once for all the forms.
        std::vector<std::size_t> nearestOf(newRest.size() / 2, 0);
        for (std::size_t v = 0; v * 2 + 1 < newRest.size(); ++v)
        {
            const float nx = (newRest[v * 2] - to[0]) / to[2];
            const float ny = (newRest[v * 2 + 1] - to[1]) / to[3];
            float best = 1.0e30f;
            for (std::size_t o = 0; o * 2 + 1 < oldRest.size(); ++o)
            {
                const float ax = nx - (oldRest[o * 2] - from[0]) / from[2];
                const float ay = ny - (oldRest[o * 2 + 1] - from[1]) / from[3];
                if (ax * ax + ay * ay < best)
                {
                    best = ax * ax + ay * ay;
                    nearestOf[v] = o;
                }
            }
        }
        PieceForms carried = forms;
        for (std::size_t f = 0; f < forms.vertices.size(); ++f)
        {
            carried.vertices[f] = newRest;
            for (std::size_t v = 0; v * 2 + 1 < newRest.size(); ++v)
            {
                const std::size_t nearest = nearestOf[v];
                if (nearest * 2 + 1 < oldRest.size())
                {
                    carried.vertices[f][v * 2] += (forms.vertices[f][nearest * 2] - oldRest[nearest * 2]) * grow[0];
                    carried.vertices[f][v * 2 + 1] += (forms.vertices[f][nearest * 2 + 1] - oldRest[nearest * 2 + 1]) * grow[1];
                }
            }
        }
        writeForms(piece, carried);
        piece["vertices"] = floats(newRest);
        merge.remeshed.push_back(name);
    }
    for (const auto& piece : old.value("pieces", Json::array()))
    {
        const std::string name = piece.value("name", "");
        if (present.count(name) != 0)
        {
            continue;
        }
        // A shape is of no layer: it stays as it was, when the new atlas has a white point for it.
        if (piece.contains("shape") && made.contains("plain"))
        {
            made["pieces"].push_back(piece);
            merge.kept.push_back(name);
            continue;
        }
        merge.dropped.push_back(name);
    }
    // Once every piece is there: a shape kept after the piece it was cut to went would
    // name a piece that is not there, and the puppet would not be read.
    for (const std::string& name : merge.dropped)
    {
        unclip(made, name);
    }
    return true;
}

bool puppetSetShape(Json& puppet, const std::string& name, const std::vector<float>* points, const Json& shape, std::string& error)
{
    if (name.empty())
    {
        error = "a shape needs a name";
        return false;
    }
    if (!shape.is_null() && !shape.is_object())
    {
        error = "shape is an object: closed, fill, color, line, lineColor, taper, steps, feather, sharp";
        return false;
    }
    for (std::size_t i = 0; points && i < points->size(); ++i)
    {
        if (!std::isfinite((*points)[i]))
        {
            error = "a point is not a number";
            return false;
        }
    }
    Json trial = puppet;
    if (!trial.contains("pieces") || !trial["pieces"].is_array())
    {
        trial["pieces"] = Json::array();
    }
    const int at = findPuppetPiece(trial, name);
    if (at < 0)
    {
        if (!points)
        {
            error = "there is no piece '" + name + "': a new shape needs points";
            return false;
        }
        if (!trial.value("texture", "").empty() && !trial.contains("plain"))
        {
            error = "the atlas of this puppet has no white point for shapes: import its drawing again (it keeps the rig), which makes one";
            return false;
        }
        // Over everything there is, until it is given an order.
        float top = 0.f;
        for (const auto& other : trial["pieces"])
        {
            top = std::max(top, other.is_object() ? other.value("order", 0.f) : 0.f);
        }
        Json piece;
        piece["name"] = name;
        piece["order"] = top + 10.f;
        piece["shape"] = shape.is_object() ? shape : Json::object();
        piece["vertices"] = floats(*points);
        trial["pieces"].push_back(piece);
    }
    else
    {
        Json& piece = trial["pieces"][static_cast<std::size_t>(at)];
        if (!piece.contains("shape") || !piece["shape"].is_object())
        {
            error = "'" + name + "' is a piece of the picture, not a shape";
            return false;
        }
        for (auto it = shape.begin(); shape.is_object() && it != shape.end(); ++it)
        {
            // A null takes the setting away: it is as the engine has it by itself again.
            if (it->is_null())
            {
                piece["shape"].erase(it.key());
            }
            else
            {
                piece["shape"][it.key()] = *it;
            }
        }
        if (points)
        {
            const std::size_t before = piece.value("vertices", Json::array()).size();
            piece["vertices"] = floats(*points);
            if (before != points->size())
            {
                // Its forms and layers were of the points it had: it is at rest in all of them again.
                piece.erase("forms");
                piece.erase("layers");
            }
        }
    }
    if (!reads(trial, error))
    {
        return false;
    }
    puppet = std::move(trial);
    return true;
}

bool applyPuppetOp(Json& puppet, const PuppetAtlas* atlas, const Json& op, std::string& error)
{
    if (!op.is_object() || !op.contains("op") || !op["op"].is_string())
    {
        error = "each change needs an op";
        return false;
    }
    const std::string kind = op["op"].get<std::string>();
    const auto text = [&](const char* key, std::string& out) {
        if (!op.contains(key) || !op[key].is_string() || op[key].get<std::string>().empty())
        {
            error = kind + " needs " + key;
            return false;
        }
        out = op[key].get<std::string>();
        return true;
    };
    const auto number = [&](const char* key, float fallback, float& out) {
        out = fallback;
        if (!op.contains(key))
        {
            return true;
        }
        if (!op[key].is_number())
        {
            error = std::string(key) + " must be a number";
            return false;
        }
        out = op[key].get<float>();
        return true;
    };
    std::string name;
    if (kind == "setParameter")
    {
        float minimum = 0.f;
        float maximum = 1.f;
        float rest = 0.f;
        return text("name", name) && number("min", 0.f, minimum) && number("max", 1.f, maximum) && number("rest", 0.f, rest) &&
               puppetSetParameter(puppet, name, minimum, maximum, rest, error);
    }
    if (kind == "removeParameter")
    {
        return text("name", name) && puppetRemoveParameter(puppet, name, error);
    }
    if (kind == "remesh")
    {
        float cell = 0.f;
        if (!text("piece", name) || !number("cell", 0.f, cell))
        {
            return false;
        }
        if (!atlas)
        {
            error = "the atlas is not read";
            return false;
        }
        return puppetRemeshPiece(puppet, *atlas, name, static_cast<int>(cell), error);
    }
    if (kind == "setVertices")
    {
        std::vector<float> vertices;
        if (!text("piece", name))
        {
            return false;
        }
        if (!op.contains("vertices") || !numbers(op["vertices"], vertices))
        {
            error = "setVertices needs vertices: x, y for each";
            return false;
        }
        return puppetSetPieceVertices(puppet, atlas, name, vertices, error);
    }
    if (kind == "setKeys")
    {
        if (!text("piece", name))
        {
            return false;
        }
        std::vector<std::string> parameters;
        std::vector<std::vector<float>> points;
        const Json list = op.value("parameters", Json::array());
        const Json values = op.value("points", Json::array());
        if (!list.is_array() || !values.is_array() || list.size() != values.size())
        {
            error = "setKeys needs parameters and, for each, its points";
            return false;
        }
        for (std::size_t p = 0; p < list.size(); ++p)
        {
            std::vector<float> row;
            if (!list[p].is_string() || !numbers(values[p], row))
            {
                error = "setKeys needs parameters by name and points as numbers";
                return false;
            }
            parameters.push_back(list[p].get<std::string>());
            points.push_back(row);
        }
        return puppetSetPieceKeys(puppet, name, parameters, points, error);
    }
    if (kind == "setForm")
    {
        float form = 0.f;
        if (!text("piece", name) || !number("form", 0.f, form))
        {
            return false;
        }
        std::vector<float> vertices;
        const bool hasVertices = op.contains("vertices");
        if (hasVertices && !numbers(op["vertices"], vertices))
        {
            error = "a form's vertices are x, y for each";
            return false;
        }
        float opacity = 1.f;
        float order = 0.f;
        if (!number("opacity", 1.f, opacity) || !number("order", 0.f, order))
        {
            return false;
        }
        return puppetSetPieceForm(
            puppet, name, static_cast<int>(form), hasVertices ? &vertices : nullptr, op.contains("opacity") ? &opacity : nullptr,
            op.contains("order") ? &order : nullptr, error);
    }
    const auto pair = [&](const char* key, int count, std::vector<float>& out, bool& given) {
        given = op.contains(key);
        if (given && (!numbers(op[key], out) || static_cast<int>(out.size()) != count))
        {
            error = std::string(key) + " is " + std::to_string(count) + " numbers";
            return false;
        }
        return true;
    };
    const auto keyLists = [&](std::vector<std::string>& parameters, std::vector<std::vector<float>>& points) {
        const Json list = op.value("parameters", Json::array());
        const Json values = op.value("points", Json::array());
        if (!list.is_array() || !values.is_array() || list.size() != values.size())
        {
            error = kind + " needs parameters and, for each, its points";
            return false;
        }
        for (std::size_t p = 0; p < list.size(); ++p)
        {
            std::vector<float> row;
            if (!list[p].is_string() || !numbers(values[p], row))
            {
                error = kind + " needs parameters by name and points as numbers";
                return false;
            }
            parameters.push_back(list[p].get<std::string>());
            points.push_back(row);
        }
        return true;
    };
    if (kind == "addDeformer")
    {
        std::string type;
        std::vector<float> pivot;
        std::vector<float> bounds;
        bool hasPivot = false;
        bool hasBounds = false;
        float columns = 2.f;
        float rows = 2.f;
        if (!text("name", name) || !text("type", type) || !pair("pivot", 2, pivot, hasPivot) || !pair("bounds", 4, bounds, hasBounds) ||
            !number("columns", 2.f, columns) || !number("rows", 2.f, rows))
        {
            return false;
        }
        return puppetAddDeformer(
            puppet, name, type, op.value("parent", ""), hasPivot ? pivot.data() : nullptr, hasBounds ? bounds.data() : nullptr,
            static_cast<int>(columns), static_cast<int>(rows), error);
    }
    if (kind == "removeDeformer")
    {
        return text("name", name) && puppetRemoveDeformer(puppet, name, error);
    }
    if (kind == "setParent")
    {
        const bool deformer = op.contains("deformer");
        if (!text(deformer ? "deformer" : "piece", name))
        {
            return false;
        }
        if (op.contains("parent") && !op["parent"].is_string())
        {
            error = "parent is a deformer's name, or \"\"";
            return false;
        }
        return puppetSetParent(puppet, deformer, name, op.value("parent", ""), error);
    }
    if (kind == "setDeformer")
    {
        std::vector<float> pivot;
        std::vector<float> bounds;
        bool hasPivot = false;
        bool hasBounds = false;
        float columns = 0.f;
        float rows = 0.f;
        if (!text("deformer", name) || !pair("pivot", 2, pivot, hasPivot) || !pair("bounds", 4, bounds, hasBounds) ||
            !number("columns", 0.f, columns) || !number("rows", 0.f, rows))
        {
            return false;
        }
        const int columnCount = static_cast<int>(columns);
        const int rowCount = static_cast<int>(rows);
        return puppetSetDeformerRest(
            puppet, name, hasPivot ? pivot.data() : nullptr, hasBounds ? bounds.data() : nullptr,
            op.contains("columns") ? &columnCount : nullptr, op.contains("rows") ? &rowCount : nullptr, error);
    }
    if (kind == "setDeformerKeys")
    {
        std::vector<std::string> parameters;
        std::vector<std::vector<float>> points;
        return text("deformer", name) && keyLists(parameters, points) && puppetSetDeformerKeys(puppet, name, parameters, points, error);
    }
    if (kind == "setDeformerForm")
    {
        float form = 0.f;
        float angle = 0.f;
        float scale = 1.f;
        std::vector<float> pivot;
        bool hasPivot = false;
        std::vector<float> points;
        if (!text("deformer", name) || !number("form", 0.f, form) || !number("angle", 0.f, angle) || !number("scale", 1.f, scale) ||
            !pair("pivot", 2, pivot, hasPivot))
        {
            return false;
        }
        const bool hasPoints = op.contains("points");
        if (hasPoints && !numbers(op["points"], points))
        {
            error = "a warp's points are x, y for each";
            return false;
        }
        return puppetSetDeformerForm(
            puppet, name, static_cast<int>(form), hasPivot ? pivot.data() : nullptr, op.contains("angle") ? &angle : nullptr,
            op.contains("scale") ? &scale : nullptr, hasPoints ? &points : nullptr, error);
    }
    if (kind == "setClip")
    {
        if (!text("piece", name))
        {
            return false;
        }
        std::vector<std::string> clips;
        for (const auto& clip : op.value("clip", Json::array()))
        {
            if (!clip.is_string())
            {
                error = "clip is a list of pieces' names";
                return false;
            }
            clips.push_back(clip.get<std::string>());
        }
        return puppetSetClip(puppet, name, clips, error);
    }
    if (kind == "setExpressions")
    {
        return puppetSetExpressions(puppet, op.value("expressions", Json()), error);
    }
    if (kind == "setLife")
    {
        return puppetSetLife(puppet, op.value("life", Json()), error);
    }
    if (kind == "renamePiece" || kind == "renameDeformer" || kind == "renameParameter")
    {
        const char* key = kind == "renamePiece" ? "piece" : (kind == "renameDeformer" ? "deformer" : "name");
        std::string to;
        if (!text(key, name) || !text("to", to))
        {
            return false;
        }
        return kind == "renamePiece"      ? puppetRenamePiece(puppet, name, to, error)
               : kind == "renameDeformer" ? puppetRenameDeformer(puppet, name, to, error)
                                          : puppetRenameParameter(puppet, name, to, error);
    }
    if (kind == "removePiece")
    {
        return text("piece", name) && puppetRemovePiece(puppet, name, error);
    }
    if (kind == "setShape")
    {
        if (!text("piece", name))
        {
            return false;
        }
        std::vector<float> points;
        const bool hasPoints = op.contains("points");
        if (hasPoints && (!numbers(op["points"], points) || points.size() % 2 != 0))
        {
            error = "points are x and y for each point of the outline";
            return false;
        }
        // All of it or none: the shape, then where it is among the others.
        Json trial = puppet;
        if (!puppetSetShape(trial, name, hasPoints ? &points : nullptr, op.value("shape", Json()), error))
        {
            return false;
        }
        Json* piece = pieceOf(trial, name, error);
        if (!piece)
        {
            return false;
        }
        for (const char* key : {"order", "opacity"})
        {
            if (op.contains(key))
            {
                if (!op[key].is_number())
                {
                    error = std::string(key) + " must be a number";
                    return false;
                }
                // A piece with keys is drawn with each form's own, where the form says one:
                // the piece's would change nothing, and say it had.
                const auto forms = piece->find("forms");
                bool everyForm = piece->contains("keys") && forms != piece->end() && forms->is_array() && !forms->empty();
                for (std::size_t f = 0; everyForm && f < forms->size(); ++f)
                {
                    everyForm = (*forms)[f].is_object() && (*forms)[f].contains(key);
                }
                if (everyForm)
                {
                    error = "'" + name + "' has keys, and each of its forms has its own " + key + ": set it with setForm, a form at a time";
                    return false;
                }
                (*piece)[key] = op[key];
            }
        }
        if (op.contains("blend"))
        {
            if (!op["blend"].is_string())
            {
                error = "blend is normal, multiply or add";
                return false;
            }
            (*piece)["blend"] = op["blend"];
        }
        if (op.contains("glow"))
        {
            if (!op["glow"].is_number())
            {
                error = "glow must be a number";
                return false;
            }
            (*piece)["glow"] = op["glow"];
        }
        if (op.contains("parent") && (!op["parent"].is_string() || !puppetSetParent(trial, false, name, op["parent"].get<std::string>(), error)))
        {
            error = error.empty() ? std::string("parent is a deformer's name") : error;
            return false;
        }
        if (op.contains("clip"))
        {
            std::vector<std::string> clips;
            for (const auto& clip : op["clip"].is_array() ? op["clip"] : Json::array())
            {
                if (clip.is_string())
                {
                    clips.push_back(clip.get<std::string>());
                }
            }
            if (!op["clip"].is_array() || clips.size() != op["clip"].size())
            {
                error = "clip is a list of pieces' names";
                return false;
            }
            if (!puppetSetClip(trial, name, clips, error))
            {
                return false;
            }
        }
        if (!reads(trial, error))
        {
            return false;
        }
        puppet = std::move(trial);
        return true;
    }
    error = "there is no op '" + kind + "'";
    return false;
}

Json describePuppet(const Json& puppet)
{
    Json pieces = Json::array();
    for (const auto& piece : puppet.value("pieces", Json::array()))
    {
        if (!piece.is_object())
        {
            continue;
        }
        std::size_t forms = 1;
        const Json keys = piece.value("keys", Json::object());
        for (const auto& values : keys.value("points", Json::array()))
        {
            forms *= std::max<std::size_t>(values.size(), 1);
        }
        pieces.push_back(
            {{"name", piece.value("name", "")},
             {"order", piece.value("order", 0.f)},
             {"opacity", piece.value("opacity", 1.f)},
             {"parent", piece.value("parent", "")},
             {"clip", piece.value("clip", Json::array())},
             {"vertices", piece.value("vertices", Json::array()).size() / 2},
             {"triangles", piece.value("indices", Json::array()).size() / 3},
             {"keys", keys},
             {"forms", forms}});
        if (piece.contains("shape"))
        {
            // A shape: its vertices are the points of its outline, and it has no triangles of its own.
            pieces.back()["shape"] = piece["shape"];
        }
        // How it is laid over what is behind, when it is not just over it.
        for (const char* key : {"blend", "glow"})
        {
            if (piece.contains(key))
            {
                pieces.back()[key] = piece[key];
            }
        }
    }
    Json deformers = Json::array();
    for (const auto& deformer : puppet.value("deformers", Json::array()))
    {
        if (!deformer.is_object())
        {
            continue;
        }
        std::size_t forms = 1;
        const Json keys = deformer.value("keys", Json::object());
        for (const auto& values : keys.value("points", Json::array()))
        {
            forms *= std::max<std::size_t>(values.size(), 1);
        }
        Json made = {{"name", deformer.value("name", "")}, {"type", deformer.value("type", "rotation")},
                     {"parent", deformer.value("parent", "")}, {"keys", keys}, {"forms", forms}};
        for (const char* key : {"pivot", "bounds", "columns", "rows"})
        {
            if (deformer.contains(key))
            {
                made[key] = deformer[key];
            }
        }
        deformers.push_back(made);
    }
    return {{"width", puppet.value("width", 0.f)},
            {"height", puppet.value("height", 0.f)},
            {"origin", puppet.value("origin", Json::array())},
            {"pixelsPerUnit", puppet.value("pixelsPerUnit", 0.f)},
            {"texture", puppet.value("texture", "")},
            {"plain", puppet.value("plain", Json::array())},
            {"parameters", puppet.value("parameters", Json::array())},
            {"deformers", deformers},
            {"expressions", puppet.value("expressions", Json::array())},
            {"life", puppet.value("life", Json::object())},
            {"pieces", pieces}};
}

PuppetLayersResult makePuppetFromLayers(
    std::vector<PuppetLayer>& layers, int width, int height, const std::filesystem::path& projectDir, const std::string& name,
    float pixelsPerUnit, bool keepRig)
{
    PuppetLayersResult result;
    std::vector<int> kept;
    std::vector<PackRect> sizes;
    for (std::size_t i = 0; i < layers.size(); ++i)
    {
        const PuppetLayer& layer = layers[i];
        if (layer.rgba.empty() || layer.width <= 0 || layer.height <= 0 || layer.opacity <= 0.f)
        {
            continue;
        }
        kept.push_back(static_cast<int>(i));
        sizes.push_back({0, 0, layer.width, layer.height});
    }
    if (kept.empty())
    {
        result.error = "there is no layer with a picture";
        return result;
    }
    // And a small block of opaque white, last: what the puppet's shapes are drawn with.
    constexpr int kPlain = 4;
    sizes.push_back({0, 0, kPlain, kPlain});
    // The smallest square atlas they fit, two pixels apart.
    constexpr int kPadding = 2;
    constexpr int kMaxAtlas = 8192;
    std::vector<PackRect> placed;
    int side = 256;
    while (side <= kMaxAtlas && !shelfPack(side, side, kPadding, sizes, placed))
    {
        side *= 2;
    }
    if (side > kMaxAtlas)
    {
        result.error = "the layers do not fit an atlas of 8192";
        return result;
    }
    result.atlasSize = side;
    PuppetAtlas atlas;
    atlas.width = atlas.height = side;
    atlas.rgba.assign(static_cast<std::size_t>(side) * static_cast<std::size_t>(side) * 4, 0);
    const PackRect plainAt = placed[kept.size()];
    for (int y = 0; y < kPlain; ++y)
    {
        const std::size_t row = (static_cast<std::size_t>(plainAt.y + y) * side + plainAt.x) * 4;
        std::fill(atlas.rgba.begin() + static_cast<std::ptrdiff_t>(row), atlas.rgba.begin() + static_cast<std::ptrdiff_t>(row + kPlain * 4), 255);
    }
    Json pieces = Json::array();
    std::set<std::string> names;
    for (std::size_t k = 0; k < kept.size(); ++k)
    {
        PuppetLayer& layer = layers[static_cast<std::size_t>(kept[k])];
        const PackRect& where = placed[k];
        bleedLayerColour(layer.rgba, layer.width, layer.height);
        for (int y = 0; y < layer.height; ++y)
        {
            std::copy(
                layer.rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y) * layer.width * 4),
                layer.rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y + 1) * layer.width * 4),
                atlas.rgba.begin() + static_cast<std::ptrdiff_t>((static_cast<std::size_t>(where.y + y) * side + where.x) * 4));
        }
        const float region[4] = {
            static_cast<float>(layer.left), static_cast<float>(layer.top), static_cast<float>(layer.width),
            static_cast<float>(layer.height)};
        Json vertices;
        Json uvs;
        Json indices;
        const int triangles = puppetCellMesh(
            atlas, region, static_cast<float>(where.x - layer.left), static_cast<float>(where.y - layer.top), 0, vertices, uvs, indices);
        if (triangles == 0)
        {
            continue;
        }
        std::string pieceName = layer.name.empty() ? "layer" : layer.name;
        for (int n = 2; names.count(pieceName) != 0; ++n)
        {
            pieceName = (layer.name.empty() ? "layer" : layer.name) + " " + std::to_string(n);
        }
        names.insert(pieceName);
        Json piece;
        piece["name"] = pieceName;
        // The layers' order, the lowest first, with room between to put pieces in.
        piece["order"] = (kept[k] + 1) * 10;
        piece["opacity"] = layer.opacity;
        piece["region"] = {region[0], region[1], region[2], region[3]};
        piece["vertices"] = vertices;
        piece["uvs"] = uvs;
        piece["indices"] = indices;
        pieces.push_back(piece);
        result.pieces.push_back(
            {{"name", pieceName}, {"rect", {layer.left, layer.top, layer.width, layer.height}}, {"triangles", triangles}});
    }
    if (pieces.empty())
    {
        result.error = "no layer shows anything";
        return result;
    }
    const std::filesystem::path contentDir = projectDir / "Content";
    std::error_code made;
    std::filesystem::create_directories(contentDir, made);
    const std::filesystem::path atlasPath = contentDir / (name + "_atlas.png");
    const std::filesystem::path puppetPath = contentDir / (name + ".mhpuppet");
    mh::Image sheet;
    sheet.width = sheet.height = side;
    sheet.pixels = std::move(atlas.rgba);
    result.textureFile = "Content/" + name + "_atlas.png";
    result.puppetFile = "Content/" + name + ".mhpuppet";
    Json puppet;
    puppet["version"] = 1;
    puppet["width"] = width;
    puppet["height"] = height;
    puppet["origin"] = {static_cast<float>(width) * 0.5f, static_cast<float>(height)};
    puppet["pixelsPerUnit"] = pixelsPerUnit > 0.f ? pixelsPerUnit : 1000.f;
    puppet["texture"] = result.textureFile;
    // The middle of the white block.
    puppet["plain"] = {(static_cast<float>(plainAt.x) + kPlain * 0.5f) / static_cast<float>(side),
                       (static_cast<float>(plainAt.y) + kPlain * 0.5f) / static_cast<float>(side)};
    puppet["parameters"] = Json::array();
    puppet["deformers"] = Json::array();
    puppet["pieces"] = pieces;
    // The rig of the puppet it replaces, when there is one to keep.
    std::error_code there;
    if (keepRig && std::filesystem::exists(puppetPath, there))
    {
        Json old;
        std::string oldError;
        if (loadPuppetFile(puppetPath, old, oldError))
        {
            if (!puppetMergeRig(puppet, old, side, result.merge, result.error))
            {
                return result;
            }
            result.merged = true;
            if (pixelsPerUnit > 0.f)
            {
                puppet["pixelsPerUnit"] = pixelsPerUnit;
            }
        }
    }
    // The atlas is written once the puppet is known to be read: the old puppet's pieces are
    // where they are in the old atlas, and a new atlas under an old puppet would leave every
    // one of them out of place.
    if (!reads(puppet, result.error))
    {
        return result;
    }
    if (!mh::saveImage(atlasPath, sheet))
    {
        result.error = "could not write the atlas";
        return result;
    }
    if (!savePuppetFile(puppetPath, puppet, result.error))
    {
        return result;
    }
    return result;
}

bool readPictureFolderLayers(
    const std::filesystem::path& folder, int& width, int& height, std::vector<PuppetLayer>& layers, std::string& error)
{
    layers.clear();
    width = height = 0;
    std::error_code failed;
    if (!std::filesystem::is_directory(folder, failed))
    {
        error = "that is not a folder";
        return false;
    }
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(folder, failed))
    {
        std::string extension = mh::pathToUtf8(entry.path().extension());
        std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (entry.is_regular_file(failed) && (extension == ".png" || extension == ".tga" || extension == ".bmp" || extension == ".jpg" || extension == ".jpeg"))
        {
            files.push_back(entry.path());
        }
    }
    std::sort(files.begin(), files.end());
    for (const std::filesystem::path& file : files)
    {
        mh::Image image;
        if (!mh::loadImage(file, image, mh::ColorSpace::sRGB) || image.empty())
        {
            error = "could not read " + mh::pathToUtf8(file.filename());
            return false;
        }
        width = std::max(width, image.width);
        height = std::max(height, image.height);
        // Cut to what it shows.
        int low[2] = {image.width, image.height};
        int high[2] = {-1, -1};
        for (int y = 0; y < image.height; ++y)
        {
            for (int x = 0; x < image.width; ++x)
            {
                if (image.pixels[(static_cast<std::size_t>(y) * image.width + static_cast<std::size_t>(x)) * 4 + 3] > 0)
                {
                    low[0] = std::min(low[0], x);
                    low[1] = std::min(low[1], y);
                    high[0] = std::max(high[0], x);
                    high[1] = std::max(high[1], y);
                }
            }
        }
        if (high[0] < low[0])
        {
            continue;
        }
        PuppetLayer layer;
        layer.name = mh::pathToUtf8(file.stem());
        layer.left = low[0];
        layer.top = low[1];
        layer.width = high[0] - low[0] + 1;
        layer.height = high[1] - low[1] + 1;
        layer.rgba.resize(static_cast<std::size_t>(layer.width) * static_cast<std::size_t>(layer.height) * 4);
        for (int y = 0; y < layer.height; ++y)
        {
            const auto from = image.pixels.begin() +
                              static_cast<std::ptrdiff_t>((static_cast<std::size_t>(low[1] + y) * image.width + static_cast<std::size_t>(low[0])) * 4);
            std::copy(
                from, from + static_cast<std::ptrdiff_t>(layer.width) * 4,
                layer.rgba.begin() + static_cast<std::ptrdiff_t>(static_cast<std::size_t>(y) * layer.width * 4));
        }
        layers.push_back(std::move(layer));
    }
    if (layers.empty())
    {
        error = "the folder has no picture that shows anything";
        return false;
    }
    return true;
}

} // namespace mh::editor
