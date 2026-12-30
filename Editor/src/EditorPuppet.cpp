// The puppet editor: a window to make a puppet's meshes, parameters and forms (PuppetEdit.h
// has the changes themselves; this is how they are drawn and done by hand).

#include "Editor.h"

#include "NativeDialog.h"
#include "PuppetEdit.h"
#include "InochiImport.h"
#include "PuppetImport.h"

#include "MostlyHarmless/ExpressionRig.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/Puppet.h"
#include "MostlyHarmless/PuppetAsset.h"
#include "MostlyHarmless/Scene.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>

struct PuppetEditorState
{
    bool open = false;
    // From the project's folder, as a scene names it.
    std::string file;
    nlohmann::json puppet;
    mh::editor::PuppetAtlas atlas;
    std::uint64_t texture = 0;
    // What the engine makes of the file as it is now: what the canvas draws.
    std::shared_ptr<mh::PuppetAsset> asset;
    // One for each of the asset's parameters.
    std::vector<float> values;
    bool changed = false;
    std::string error;
    std::vector<std::string> undo;

    // The piece worked on, by name ("" for none).
    std::string piece;
    // 0: the forms (vertices are moved for the key the parameters are on).
    // 1: the mesh (vertices of the mesh at rest are added, moved and taken away).
    int mode = 0;
    // Moving a vertex takes those within this many pixels with it, less the further. 0: only it.
    float brush = 0.f;
    int cell = 0;

    float zoom = 0.f;
    float pan[2] = {0.f, 0.f};
    int dragged = -1;
    bool dragSaved = false;
    // The form's vertices when the drag began, and which move and how much.
    std::vector<float> dragFrom;
    std::vector<float> dragWeight;
    float dragStart[2] = {0.f, 0.f};

    char parameterName[64] = {};
    char importSource[512] = {};
    char importName[64] = {};

    // The deformer worked on, by name ("" for none): a piece or a deformer, never both.
    std::string deformer;
    // What of it is dragged: 1 its pivot, 2 its angle, 3 a point of its grid.
    int dragKind = 0;
    char deformerName[64] = {};
    char expressionName[64] = {};

    // Try it: the puppet as a rig moves it, with its expressions and what it does by itself.
    bool play = false;
    // Importing over a puppet that is there keeps its rig.
    bool keepRig = true;
    // What the last import did to the rig, shown under the bar.
    std::string note;
    // The name being typed for the piece, deformer or parameter of key renameOf.
    std::string renameOf;
    char renameBuffer[64] = {};
    std::unique_ptr<mh::ExpressionRig> rig;
    float voice = 0.f;
};

namespace
{

using State = PuppetEditorState;
using Json = nlohmann::json;

// The engine's reading of the file as it is, and a value for each parameter: kept by name.
void rebuild(State& state)
{
    std::vector<std::pair<std::string, float>> kept;
    if (state.asset)
    {
        for (std::size_t p = 0; p < state.asset->parameters().size() && p < state.values.size(); ++p)
        {
            kept.push_back({state.asset->parameters()[p].name, state.values[p]});
        }
    }
    auto asset = std::make_shared<mh::PuppetAsset>();
    std::string error;
    if (!asset->parse(state.puppet.dump(), error))
    {
        state.error = error;
        return;
    }
    state.asset = asset;
    // The rig that tries it is made again from the file as it is now.
    state.rig.reset();
    state.values.assign(asset->parameters().size(), 0.f);
    for (std::size_t p = 0; p < state.values.size(); ++p)
    {
        const mh::ExpressionParameter& parameter = asset->parameters()[p];
        state.values[p] = parameter.rest;
        for (const auto& old : kept)
        {
            if (old.first == parameter.name)
            {
                state.values[p] = std::clamp(old.second, parameter.minimum, parameter.maximum);
            }
        }
    }
}

// One change, undone with Ctrl+Z: the file as it was is kept, the change is tried, and
// what it says when refused is shown.
bool change(State& state, bool remember, const std::function<bool(Json&, std::string&)>& how)
{
    const std::string before = remember ? state.puppet.dump() : std::string();
    std::string error;
    if (!how(state.puppet, error))
    {
        state.error = error;
        return false;
    }
    state.error.clear();
    if (remember)
    {
        state.undo.push_back(before);
        if (state.undo.size() > 64)
        {
            state.undo.erase(state.undo.begin());
        }
    }
    state.changed = true;
    rebuild(state);
    return true;
}

// Keeps the file as it is now for Ctrl+Z, before a change made little by little (a drag).
void remember(State& state)
{
    state.undo.push_back(state.puppet.dump());
    if (state.undo.size() > 64)
    {
        state.undo.erase(state.undo.begin());
    }
}

int parameterIndex(const State& state, const std::string& name)
{
    for (std::size_t p = 0; state.asset && p < state.asset->parameters().size(); ++p)
    {
        if (state.asset->parameters()[p].name == name)
        {
            return static_cast<int>(p);
        }
    }
    return -1;
}

// The keys of a piece as the file has them.
void pieceKeys(const Json& piece, std::vector<std::string>& parameters, std::vector<std::vector<float>>& points)
{
    parameters.clear();
    points.clear();
    const Json keys = piece.value("keys", Json::object());
    const Json names = keys.value("parameters", Json::array());
    const Json values = keys.value("points", Json::array());
    for (std::size_t p = 0; p < names.size() && p < values.size(); ++p)
    {
        std::vector<float> row;
        for (const auto& value : values[p])
        {
            row.push_back(value.is_number() ? value.get<float>() : 0.f);
        }
        parameters.push_back(names[p].is_string() ? names[p].get<std::string>() : std::string());
        points.push_back(row);
    }
}

// The form the parameters are on now: each parameter of the piece's keys must be at one
// of its key values. -1 when one is between keys, with which.
int formAtValues(const State& state, const Json& piece, std::string& between)
{
    std::vector<std::string> parameters;
    std::vector<std::vector<float>> points;
    pieceKeys(piece, parameters, points);
    int form = 0;
    int stride = 1;
    for (std::size_t p = 0; p < parameters.size(); ++p)
    {
        const int index = parameterIndex(state, parameters[p]);
        const float value = index >= 0 ? state.values[static_cast<std::size_t>(index)] : 0.f;
        int found = -1;
        for (std::size_t k = 0; k < points[p].size(); ++k)
        {
            if (std::abs(points[p][k] - value) < 1.0e-4f)
            {
                found = static_cast<int>(k);
            }
        }
        if (found < 0)
        {
            between = parameters[p];
            return -1;
        }
        form += found * stride;
        stride *= static_cast<int>(points[p].size());
    }
    return form;
}

// The vertices of one form as the file has them (the mesh at rest when it gives none).
std::vector<float> formVertices(const Json& piece, int form)
{
    std::vector<float> out;
    const Json forms = piece.value("forms", Json::array());
    const Json* from = &piece["vertices"];
    if (form >= 0 && static_cast<std::size_t>(form) < forms.size() && forms[static_cast<std::size_t>(form)].contains("vertices"))
    {
        from = &forms[static_cast<std::size_t>(form)]["vertices"];
    }
    for (const auto& value : *from)
    {
        out.push_back(value.is_number() ? value.get<float>() : 0.f);
    }
    return out;
}

// A field with a name that is changed on Enter; key says whose it is, so the typing is not
// lost from one frame to the next. True with the new name in to.
bool renameField(State& state, const char* label, const std::string& key, const std::string& name, std::string& to)
{
    if (state.renameOf != key)
    {
        state.renameOf = key;
        std::snprintf(state.renameBuffer, sizeof(state.renameBuffer), "%s", name.c_str());
    }
    ImGui::SetNextItemWidth(150.f);
    if (ImGui::InputText(label, state.renameBuffer, sizeof(state.renameBuffer), ImGuiInputTextFlags_EnterReturnsTrue))
    {
        to = state.renameBuffer;
        state.renameOf.clear();
        return !to.empty() && to != name;
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Enter to rename: everything that uses this name follows.");
    }
    return false;
}

using SetKeys = std::function
<void(const std::vector<std::string>&, const std::vector<std::vector<float>>&)>;

// The keys of a piece or of a deformer: the parameters they are on, the values of each
// (click one to put the parameter on it), a key added where the parameter is.
void drawKeys(State& state, const Json& entry, const SetKeys& set)
{
    std::vector<std::string> keyParameters;
    std::vector<std::vector<float>> keyPoints;
    pieceKeys(entry, keyParameters, keyPoints);
    const auto setKeys = [&]() { set(keyParameters, keyPoints); };
    for (std::size_t p = 0; p < keyParameters.size(); ++p)
    {
        ImGui::PushID(static_cast<int>(p));
        ImGui::TextUnformatted(keyParameters[p].c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove"))
        {
            keyParameters.erase(keyParameters.begin() + static_cast<std::ptrdiff_t>(p));
            keyPoints.erase(keyPoints.begin() + static_cast<std::ptrdiff_t>(p));
            setKeys();
            ImGui::PopID();
            break;
        }
        const int index = parameterIndex(state, keyParameters[p]);
        for (std::size_t k = 0; k < keyPoints[p].size(); ++k)
        {
            ImGui::PushID(static_cast<int>(k));
            char label[32];
            std::snprintf(label, sizeof(label), "%.2f", keyPoints[p][k]);
            const bool on = index >= 0 && std::abs(state.values[static_cast<std::size_t>(index)] - keyPoints[p][k]) < 1.0e-4f;
            if (on)
            {
                ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.2f, 0.5f, 0.8f, 1.f));
            }
            // Clicking a key puts the parameter on it, to shape that form.
            if (ImGui::SmallButton(label) && index >= 0)
            {
                state.values[static_cast<std::size_t>(index)] = keyPoints[p][k];
            }
            if (on)
            {
                ImGui::PopStyleColor();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Click: put the parameter on this key. Right-click: take the key away.");
            }
            if (ImGui::IsItemClicked(ImGuiMouseButton_Right) && keyPoints[p].size() > 1)
            {
                keyPoints[p].erase(keyPoints[p].begin() + static_cast<std::ptrdiff_t>(k));
                setKeys();
                ImGui::PopID();
                break;
            }
            ImGui::SameLine();
            ImGui::PopID();
        }
        if (ImGui::SmallButton("+ key here") && index >= 0)
        {
            const float value = state.values[static_cast<std::size_t>(index)];
            bool there = false;
            for (float point : keyPoints[p])
            {
                there = there || std::abs(point - value) < 1.0e-4f;
            }
            if (!there)
            {
                keyPoints[p].push_back(value);
                std::sort(keyPoints[p].begin(), keyPoints[p].end());
                setKeys();
            }
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A key at the value the parameter has now. It starts as the piece is there.");
        }
        ImGui::PopID();
    }
    if (keyParameters.size() < 2 && !state.asset->parameters().empty())
    {
        ImGui::SetNextItemWidth(-1.f);
        if (ImGui::BeginCombo("##AddKeyParameter", "Add keys on a parameter..."))
        {
            for (const mh::ExpressionParameter& parameter : state.asset->parameters())
            {
                if (std::find(keyParameters.begin(), keyParameters.end(), parameter.name) != keyParameters.end())
                {
                    continue;
                }
                if (ImGui::Selectable(parameter.name.c_str()))
                {
                    // A key at each end and one at rest when it is between them.
                    std::vector<float> row{parameter.minimum};
                    if (parameter.rest > parameter.minimum + 1.0e-4f && parameter.rest < parameter.maximum - 1.0e-4f)
                    {
                        row.push_back(parameter.rest);
                    }
                    row.push_back(parameter.maximum);
                    keyParameters.push_back(parameter.name);
                    keyPoints.push_back(row);
                    setKeys();
                }
            }
            ImGui::EndCombo();
        }
    }
}

// A move on the canvas taken back through the deformers above (from parent up), at a
// point: what move in the space under them makes that move where it is drawn.
void moveBack(const mh::PuppetAsset& asset, int parent, const std::vector<float>& shown, float x, float y, const float moved[2], float out[2])
{
    out[0] = moved[0];
    out[1] = moved[1];
    if (parent < 0)
    {
        return;
    }
    float p0[2] = {x, y};
    float px[2] = {x + 1.f, y};
    float py[2] = {x, y + 1.f};
    asset.deformPoint(parent, shown.data(), shown.size(), p0[0], p0[1]);
    asset.deformPoint(parent, shown.data(), shown.size(), px[0], px[1]);
    asset.deformPoint(parent, shown.data(), shown.size(), py[0], py[1]);
    const float a = px[0] - p0[0];
    const float b = py[0] - p0[0];
    const float c = px[1] - p0[1];
    const float d = py[1] - p0[1];
    const float det = a * d - b * c;
    if (std::abs(det) > 1.0e-6f)
    {
        out[0] = (d * moved[0] - b * moved[1]) / det;
        out[1] = (-c * moved[0] + a * moved[1]) / det;
    }
}

// What a piece covers at rest: x, y, width, height.
void pieceBox(const Json& piece, float box[4])
{
    const std::vector<float> rest = formVertices(piece, -1);
    float low[2] = {1.0e30f, 1.0e30f};
    float high[2] = {-1.0e30f, -1.0e30f};
    for (std::size_t i = 0; i + 1 < rest.size(); i += 2)
    {
        low[0] = std::min(low[0], rest[i]);
        low[1] = std::min(low[1], rest[i + 1]);
        high[0] = std::max(high[0], rest[i]);
        high[1] = std::max(high[1], rest[i + 1]);
    }
    box[0] = low[0];
    box[1] = low[1];
    box[2] = std::max(1.f, high[0] - low[0]);
    box[3] = std::max(1.f, high[1] - low[1]);
}

// A combo of the puppet's parameters. True when another was picked.
bool pickParameter(State& state, const char* label, std::string& name, bool none)
{
    bool picked = false;
    if (ImGui::BeginCombo(label, name.empty() ? "(none)" : name.c_str()))
    {
        if (none && ImGui::Selectable("(none)", name.empty()))
        {
            name.clear();
            picked = true;
        }
        for (const mh::ExpressionParameter& parameter : state.asset->parameters())
        {
            if (ImGui::Selectable(parameter.name.c_str(), parameter.name == name) && parameter.name != name)
            {
                name = parameter.name;
                picked = true;
            }
        }
        ImGui::EndCombo();
    }
    return picked;
}

// The deformer worked on: what it hangs from, how it is at rest, its form for the key the
// parameters are on, its keys.
void drawDeformerPanel(State& state)
{
    const int index = mh::editor::findPuppetDeformer(state.puppet, state.deformer);
    if (index < 0)
    {
        ImGui::TextWrapped("Pick a piece to work on its mesh, its keys and its forms, or a deformer to work on what hangs from it.");
        return;
    }
    const Json entry = state.puppet["deformers"][static_cast<std::size_t>(index)];
    const std::string name = state.deformer;
    const bool warp = entry.value("type", "rotation") == "warp";
    ImGui::TextDisabled("%s", warp ? "Warp" : "Rotation");
    {
        std::string to;
        if (renameField(state, "Name##deformer", "deformer:" + name, name, to))
        {
            if (change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetRenameDeformer(puppet, name, to, error); }))
            {
                state.deformer = to;
                return;
            }
        }
    }
    const std::string above = entry.value("parent", "");
    ImGui::SetNextItemWidth(150.f);
    if (ImGui::BeginCombo("Hangs from", above.empty() ? "(nothing)" : above.c_str()))
    {
        if (ImGui::Selectable("(nothing)", above.empty()) && !above.empty())
        {
            change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetParent(puppet, true, name, "", error); });
        }
        for (const auto& other : state.puppet.value("deformers", Json::array()))
        {
            const std::string otherName = other.value("name", "");
            if (otherName != name && ImGui::Selectable(otherName.c_str(), otherName == above) && otherName != above)
            {
                change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetParent(puppet, true, name, otherName, error); });
            }
        }
        ImGui::EndCombo();
    }
    std::vector<std::string> keyParameters;
    std::vector<std::vector<float>> keyPoints;
    pieceKeys(entry, keyParameters, keyPoints);
    const bool keyed = !keyParameters.empty();
    std::string between;
    const int form = formAtValues(state, entry, between);
    mh::PuppetDeformerForm posed;
    state.asset->poseDeformer(index, state.values.data(), state.values.size(), posed);
    if (!warp)
    {
        const Json pivotJson = entry.value("pivot", Json::array({0.f, 0.f}));
        float pivot[2] = {pivotJson[0].get<float>(), pivotJson[1].get<float>()};
        const bool moved = ImGui::DragFloat2("Hinge", pivot, 1.f);
        if (ImGui::IsItemActivated())
        {
            remember(state);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The point what hangs from it turns about, at rest. Drag the ring on the canvas.");
        }
        if (moved)
        {
            change(state, false, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetDeformerRest(puppet, name, pivot, nullptr, nullptr, nullptr, error);
            });
        }
        if (keyed)
        {
            ImGui::BeginDisabled(form < 0);
            float angle = posed.angle;
            float scale = posed.scale;
            const bool turned = ImGui::DragFloat("Angle", &angle, 0.5f, -720.f, 720.f, "%.1f deg");
            if (ImGui::IsItemActivated())
            {
                remember(state);
            }
            if (turned)
            {
                change(state, false, [&](Json& puppet, std::string& error) {
                    return mh::editor::puppetSetDeformerForm(puppet, name, form, nullptr, &angle, nullptr, nullptr, error);
                });
            }
            const bool sized = ImGui::DragFloat("Scale", &scale, 0.005f, 0.01f, 20.f, "%.3f");
            if (ImGui::IsItemActivated())
            {
                remember(state);
            }
            if (sized)
            {
                change(state, false, [&](Json& puppet, std::string& error) {
                    return mh::editor::puppetSetDeformerForm(puppet, name, form, nullptr, nullptr, &scale, nullptr, error);
                });
            }
            ImGui::EndDisabled();
        }
    }
    else
    {
        const Json boundsJson = entry.value("bounds", Json::array({0.f, 0.f, 1.f, 1.f}));
        float bounds[4] = {boundsJson[0].get<float>(), boundsJson[1].get<float>(), boundsJson[2].get<float>(), boundsJson[3].get<float>()};
        const bool moved = ImGui::DragFloat4("Bounds", bounds, 1.f);
        if (ImGui::IsItemActivated())
        {
            remember(state);
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The rectangle it bends, at rest: x, y, width, height. What hangs from it should be inside.");
        }
        if (moved && bounds[2] > 0.f && bounds[3] > 0.f)
        {
            change(state, false, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetDeformerRest(puppet, name, nullptr, bounds, nullptr, nullptr, error);
            });
        }
        int cells[2] = {entry.value("columns", 1), entry.value("rows", 1)};
        if (ImGui::InputInt2("Cells", cells, ImGuiInputTextFlags_EnterReturnsTrue))
        {
            cells[0] = std::clamp(cells[0], 1, 16);
            cells[1] = std::clamp(cells[1], 1, 16);
            change(state, true, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetDeformerRest(puppet, name, nullptr, nullptr, &cells[0], &cells[1], error);
            });
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Columns and rows of the grid. Enter to set: its forms go back to rest, they were of the old grid's points.");
        }
        if (keyed && form >= 0 && ImGui::SmallButton("Straighten this form"))
        {
            std::vector<float> grid;
            for (int row = 0; row <= cells[1]; ++row)
            {
                for (int column = 0; column <= cells[0]; ++column)
                {
                    grid.push_back(bounds[0] + bounds[2] * static_cast<float>(column) / static_cast<float>(cells[0]));
                    grid.push_back(bounds[1] + bounds[3] * static_cast<float>(row) / static_cast<float>(cells[1]));
                }
            }
            change(state, true, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetDeformerForm(puppet, name, form, nullptr, nullptr, nullptr, &grid, error);
            });
        }
    }
    ImGui::Separator();
    ImGui::TextDisabled("Keys");
    drawKeys(state, entry, [&](const std::vector<std::string>& parameters, const std::vector<std::vector<float>>& points) {
        change(state, true, [&](Json& puppet, std::string& error) {
            return mh::editor::puppetSetDeformerKeys(puppet, name, parameters, points, error);
        });
    });
    if (!keyed)
    {
        ImGui::TextWrapped(warp ? "Add keys on a parameter: then drag the grid's points at each key to bend what hangs from it."
                                : "Add keys on a parameter: then give it an angle and a scale at each key.");
    }
    else if (form < 0)
    {
        ImGui::TextWrapped("'%s' is between keys: click a key to shape its form.", between.c_str());
    }
    ImGui::Separator();
    if (ImGui::SmallButton("Remove deformer"))
    {
        if (change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetRemoveDeformer(puppet, name, error); }))
        {
            state.deformer.clear();
        }
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("What hung from it hangs from what it hung from.");
    }
}

// What the character does by itself, as the file's "life": the blink, the breath, the
// look, the swings and the mouth.
void drawLife(State& state)
{
    mh::ExpressionRig read;
    std::string ignored;
    read.setLifeJson(state.asset->life().empty() ? "{}" : state.asset->life(), ignored);
    mh::ExpressionLife life = read.life();
    bool edited = false;
    const auto drag = [&](const char* label, float& value, float speed, float low, float high, const char* format) {
        ImGui::SetNextItemWidth(84.f);
        const bool moved = ImGui::DragFloat(label, &value, speed, low, high, format);
        if (ImGui::IsItemActivated())
        {
            remember(state);
        }
        edited = edited || moved;
    };
    const auto pick = [&](const char* label, std::string& name, bool none) {
        ImGui::SetNextItemWidth(112.f);
        if (pickParameter(state, label, name, none))
        {
            remember(state);
            edited = true;
        }
    };
    const std::string first = state.asset->parameters().empty() ? std::string() : state.asset->parameters()[0].name;
    if (first.empty())
    {
        ImGui::TextWrapped("Add parameters first: all of this moves parameters.");
        return;
    }

    ImGui::TextDisabled("Blink");
    ImGui::PushID("blink");
    for (std::size_t t = 0; t < life.blink.size(); ++t)
    {
        ImGui::PushID(static_cast<int>(t));
        pick("##p", life.blink[t].parameter, false);
        ImGui::SameLine();
        drag("shut at", life.blink[t].closed, 0.01f, -1000.f, 1000.f, "%.2f");
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
        {
            remember(state);
            life.blink.erase(life.blink.begin() + static_cast<std::ptrdiff_t>(t));
            edited = true;
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    if (ImGui::SmallButton("+ parameter it shuts"))
    {
        remember(state);
        life.blink.push_back({first, 0.f});
        edited = true;
    }
    if (!life.blink.empty())
    {
        drag("every", life.blinkInterval, 0.05f, 0.2f, 60.f, "%.1f s");
    }
    ImGui::PopID();

    ImGui::Separator();
    ImGui::TextDisabled("Breath");
    ImGui::PushID("breath");
    pick("parameter", life.breathParameter, true);
    if (!life.breathParameter.empty())
    {
        drag("amount", life.breathAmount, 0.01f, -1000.f, 1000.f, "%.2f");
        drag("period", life.breathPeriod, 0.05f, 0.1f, 60.f, "%.1f s");
    }
    ImGui::PopID();

    ImGui::Separator();
    ImGui::TextDisabled("Look");
    ImGui::PushID("look");
    for (std::size_t t = 0; t < life.gaze.size(); ++t)
    {
        ImGui::PushID(static_cast<int>(t));
        pick("##p", life.gaze[t].parameter, false);
        ImGui::SameLine();
        if (ImGui::SmallButton(life.gaze[t].axis == 1 ? "up" : "side"))
        {
            remember(state);
            life.gaze[t].axis = life.gaze[t].axis == 1 ? 0 : 1;
            edited = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Which way of the look moves it: to the side, or up and down. Click to change.");
        }
        ImGui::SameLine();
        drag("##amount", life.gaze[t].amount, 0.01f, -1000.f, 1000.f, "by %.2f");
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
        {
            remember(state);
            life.gaze.erase(life.gaze.begin() + static_cast<std::ptrdiff_t>(t));
            edited = true;
            ImGui::PopID();
            break;
        }
        ImGui::PopID();
    }
    if (ImGui::SmallButton("+ parameter the look moves"))
    {
        remember(state);
        life.gaze.push_back({first, 0, 1.f});
        edited = true;
    }
    if (!life.gaze.empty())
    {
        drag("speed", life.gazeSpeed, 0.1f, 0.f, 100.f, "%.1f / s");
    }
    ImGui::PopID();

    ImGui::Separator();
    ImGui::TextDisabled("Swings (hair, ears, cloth)");
    ImGui::PushID("swings");
    for (std::size_t s = 0; s < life.springs.size(); ++s)
    {
        mh::ExpressionSpring& spring = life.springs[s];
        ImGui::PushID(static_cast<int>(s));
        pick("swings", spring.output, false);
        drag("amount", spring.scale, 0.005f, -100.f, 100.f, "%.3f");
        drag("a second", spring.frequency, 0.01f, 0.05f, 20.f, "%.2f");
        drag("damping", spring.damping, 0.005f, 0.f, 2.f, "%.2f");
        drag("with its own move", spring.move, 0.01f, -100.f, 100.f, "%.2f");
        for (std::size_t i = 0; i < spring.inputs.size(); ++i)
        {
            ImGui::PushID(static_cast<int>(i));
            pick("##follows", spring.inputs[i].parameter, false);
            ImGui::SameLine();
            drag("##weight", spring.inputs[i].weight, 0.01f, -1000.f, 1000.f, "x %.2f");
            ImGui::SameLine();
            if (ImGui::SmallButton("x"))
            {
                remember(state);
                spring.inputs.erase(spring.inputs.begin() + static_cast<std::ptrdiff_t>(i));
                edited = true;
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }
        if (ImGui::SmallButton("+ parameter it follows"))
        {
            remember(state);
            spring.inputs.push_back({first, 1.f});
            edited = true;
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("Remove swing"))
        {
            remember(state);
            life.springs.erase(life.springs.begin() + static_cast<std::ptrdiff_t>(s));
            edited = true;
            ImGui::PopID();
            break;
        }
        ImGui::Spacing();
        ImGui::PopID();
    }
    if (ImGui::SmallButton("+ swing"))
    {
        remember(state);
        mh::ExpressionSpring spring;
        spring.output = first;
        spring.scale = 0.1f;
        life.springs.push_back(spring);
        edited = true;
    }
    ImGui::PopID();

    ImGui::Separator();
    ImGui::TextDisabled("Mouth with the voice");
    ImGui::PushID("mouth");
    pick("parameter", life.lipParameter, true);
    if (!life.lipParameter.empty())
    {
        drag("gain", life.lipGain, 0.05f, 0.f, 100.f, "%.2f");
        drag("floor", life.lipFloor, 0.001f, 0.f, 1.f, "%.3f");
        drag("opens in", life.lipAttack, 0.005f, 0.f, 2.f, "%.3f s");
        drag("shuts in", life.lipRelease, 0.005f, 0.f, 2.f, "%.3f s");
    }
    ImGui::PopID();

    if (edited)
    {
        mh::ExpressionRig written;
        written.setLife(life);
        const Json made = Json::parse(written.lifeJson(), nullptr, false);
        change(state, false, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetLife(puppet, made, error); });
    }
}

// The puppet's expressions: put one on to see it, save the face the sliders make as one.
void drawExpressions(State& state)
{
    const Json expressions = state.puppet.value("expressions", Json::array());
    for (std::size_t e = 0; e < expressions.size(); ++e)
    {
        const std::string name = expressions[e].value("name", "");
        ImGui::PushID(static_cast<int>(e));
        if (ImGui::SmallButton(name.c_str()))
        {
            if (state.play && state.rig)
            {
                state.rig->setExpression(state.rig->expression() == name ? std::string() : name);
            }
            else
            {
                // Not playing: the sliders are put where the face has them.
                for (std::size_t p = 0; p < state.values.size(); ++p)
                {
                    const mh::ExpressionParameter& parameter = state.asset->parameters()[p];
                    float value = parameter.rest;
                    for (const auto& entry : expressions[e].value("entries", Json::array()))
                    {
                        if (entry.value("parameter", "") != parameter.name)
                        {
                            continue;
                        }
                        const std::string mode = entry.value("mode", "set");
                        const float amount = entry.value("value", 0.f);
                        value = mode == "add" ? value + amount : (mode == "multiply" ? value * amount : amount);
                    }
                    state.values[p] = std::clamp(value, parameter.minimum, parameter.maximum);
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("x"))
        {
            Json kept = Json::array();
            for (std::size_t other = 0; other < expressions.size(); ++other)
            {
                if (other != e)
                {
                    kept.push_back(expressions[other]);
                }
            }
            change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetExpressions(puppet, kept, error); });
            ImGui::PopID();
            break;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Take this expression away.");
        }
        ImGui::PopID();
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 90.f);
    const bool entered = ImGui::InputTextWithHint("##NewExpression", "new expression", state.expressionName, sizeof(state.expressionName),
        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("Save face") || entered) && state.expressionName[0] != '\0')
    {
        // The parameters that are not at rest, as they are.
        Json entries = Json::array();
        for (std::size_t p = 0; p < state.values.size(); ++p)
        {
            const mh::ExpressionParameter& parameter = state.asset->parameters()[p];
            if (std::abs(state.values[p] - parameter.rest) > 1.0e-4f)
            {
                entries.push_back({{"parameter", parameter.name}, {"value", state.values[p]}, {"mode", "set"}});
            }
        }
        const std::string name = state.expressionName;
        Json all = Json::array();
        for (const auto& existing : expressions)
        {
            if (existing.value("name", "") != name)
            {
                all.push_back(existing);
            }
        }
        all.push_back({{"name", name}, {"entries", entries}});
        if (change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetExpressions(puppet, all, error); }))
        {
            state.expressionName[0] = '\0';
        }
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("An expression of the parameters that are not at rest now, each set to the value it has.\nA name that is there is made again.");
    }
}

} // namespace

void Editor::reloadPuppetFile(const std::string& file)
{
    const std::function<void(mh::Node&)> visit = [&](mh::Node& node) {
        for (const auto& object : node.objects())
        {
            mh::Puppet* puppet = object ? object->asPuppet() : nullptr;
            if (puppet && puppet->file() == file)
            {
                puppet->setFile("");
                puppet->setFile(file);
            }
        }
        for (const auto& child : node.children())
        {
            if (child)
            {
                visit(*child);
            }
        }
    };
    mh::PuppetAsset::forget(mh::pathFromUtf8(file));
    visit(scene().root());
}

bool Editor::puppetEditorHas(const std::string& file) const
{
    return m_puppetEditor && m_puppetEditor->open && m_puppetEditor->file == file;
}

bool Editor::puppetEditorChanged() const
{
    return m_puppetEditor && m_puppetEditor->open && m_puppetEditor->changed;
}

void Editor::puppetsAfterMove(const std::string& from, const std::string& to, const std::vector<std::string>& rewritten)
{
    const auto key = [](std::string file) {
        std::replace(file.begin(), file.end(), '\\', '/');
        std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return file;
    };
    const auto puppet = [&](const std::string& file) {
        const std::string name = key(file);
        const std::string ending = ".mhpuppet";
        return name.size() > ending.size() && name.compare(name.size() - ending.size(), ending.size(), ending) == 0;
    };
    // What the engine keeps of a puppet's file is of the file as it was: under its old
    // name, and with the old name of its atlas.
    std::vector<std::string> changed;
    if (puppet(from))
    {
        mh::PuppetAsset::forget(mh::pathFromUtf8(from));
        changed.push_back(to);
    }
    for (const std::string& file : rewritten)
    {
        if (puppet(file))
        {
            changed.push_back(file);
        }
    }
    for (const std::string& file : changed)
    {
        mh::PuppetAsset::forget(mh::pathFromUtf8(file));
    }
    if (!m_puppetEditor || !m_puppetEditor->open || m_puppetEditor->file.empty())
    {
        return;
    }
    // The editor's own copy: of the file under its old name, which a Save would write
    // again, or with the old name of the atlas in it.
    const std::string open = key(m_puppetEditor->file);
    if (open == key(from))
    {
        openPuppetEditor(to);
        return;
    }
    for (const std::string& file : changed)
    {
        if (open == key(file))
        {
            openPuppetEditor(m_puppetEditor->file);
            return;
        }
    }
}

void Editor::openPuppetEditor(const std::string& file)
{
    if (!m_puppetEditor)
    {
        m_puppetEditor = std::make_shared<PuppetEditorState>();
    }
    State& state = *m_puppetEditor;
    state.open = true;
    state.error.clear();
    if (file.empty())
    {
        return;
    }
    Json puppet;
    std::string error;
    if (!mh::editor::loadPuppetFile(mh::contentDir() / mh::pathFromUtf8(file), puppet, error))
    {
        state.error = file + ": " + error;
        return;
    }
    state.file = file;
    state.puppet = std::move(puppet);
    state.asset.reset();
    state.values.clear();
    state.undo.clear();
    state.changed = false;
    state.piece.clear();
    state.zoom = 0.f;
    state.dragged = -1;
    releaseEditorTexture(state.texture);
    state.texture = 0;
    std::string atlasError;
    if (mh::editor::loadPuppetAtlas(mh::contentDir(), state.puppet, state.atlas, atlasError))
    {
        // The editor's window turns what it draws from linear to sRGB, so the picture goes up
        // linear: as it is, it would be shown too light.
        std::vector<std::uint8_t> shown = state.atlas.rgba;
        for (std::size_t i = 0; i < shown.size(); ++i)
        {
            if (i % 4 != 3)
            {
                shown[i] = static_cast<std::uint8_t>(std::lround(255.0 * std::pow(shown[i] / 255.0, 2.2)));
            }
        }
        state.texture = uploadEditorTexture(shown.data(), state.atlas.width, state.atlas.height);
    }
    else if (state.puppet.value("texture", "").empty())
    {
        // A puppet of shapes alone has no atlas: white is all they are drawn with.
        state.atlas.width = state.atlas.height = 1;
        state.atlas.rgba.assign(4, 255);
        state.texture = uploadEditorTexture(state.atlas.rgba.data(), 1, 1);
    }
    else
    {
        state.error = atlasError;
    }
    rebuild(state);
}

void Editor::drawPuppetEditor()
{
    if (!m_puppetEditor || !m_puppetEditor->open)
    {
        return;
    }
    State& state = *m_puppetEditor;
    ImGui::SetNextWindowSize(ImVec2(1100.f, 700.f), ImGuiCond_FirstUseEver);
    ImGui::SetNextWindowBgAlpha(1.f);
    const std::string title = "Puppet editor" + (state.file.empty() ? std::string() : " - " + state.file + (state.changed ? " *" : "")) +
                              "###PuppetEditor";
    if (!ImGui::Begin(title.c_str(), &state.open, ImGuiWindowFlags_NoScrollbar))
    {
        ImGui::End();
        return;
    }
    const bool focused = ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);

    // ---- The bar: the file, and how the canvas is worked on.
    ImGui::BeginDisabled(!state.asset || !state.changed);
    if (ImGui::Button("Save"))
    {
        std::string error;
        if (mh::editor::savePuppetFile(mh::contentDir() / mh::pathFromUtf8(state.file), state.puppet, error))
        {
            state.changed = false;
            reloadPuppetFile(state.file);
        }
        else
        {
            state.error = error;
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(state.undo.empty());
    const bool undoKey = focused && ImGui::GetIO().KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_Z, false) && !ImGui::IsAnyItemActive();
    if ((ImGui::Button("Undo") || undoKey) && !state.undo.empty())
    {
        state.puppet = Json::parse(state.undo.back(), nullptr, false);
        state.undo.pop_back();
        state.changed = true;
        state.error.clear();
        rebuild(state);
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    ImGui::RadioButton("Forms", &state.mode, 0);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Drag a vertex of the piece to shape it for the key its parameters are on.\nWith no keys, the piece itself is reshaped.");
    }
    ImGui::SameLine();
    ImGui::RadioButton("Mesh", &state.mode, 1);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The piece's mesh at rest: click on the picture to add a vertex, drag one to move it,\nright-click one to take it away. The triangles are made again each time.");
    }
    ImGui::SameLine();
    ImGui::SetNextItemWidth(120.f);
    ImGui::DragFloat("Brush", &state.brush, 1.f, 0.f, 2000.f, "%.0f px");
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("In Forms: moving a vertex takes the ones this near with it, less the further. 0 moves only it.");
    }
    ImGui::SameLine();
    if (ImGui::Button("Fit"))
    {
        state.zoom = 0.f;
    }
    ImGui::SameLine();
    if (ImGui::Button("New / Import..."))
    {
        ImGui::OpenPopup("PuppetImport");
    }
    if (ImGui::BeginPopup("PuppetImport"))
    {
        ImGui::TextWrapped("Makes a puppet of a drawing: a layered .psd, or a folder with a picture for each part.");
        ImGui::InputText("Source", state.importSource, sizeof(state.importSource));
        ImGui::SameLine();
        if (ImGui::SmallButton("Folder..."))
        {
            std::filesystem::path picked;
            if (pickFolderDialog(picked, L"A folder with a picture for each part"))
            {
                std::snprintf(state.importSource, sizeof(state.importSource), "%s", mh::pathToUtf8(picked).c_str());
            }
        }
        ImGui::InputText("Name", state.importName, sizeof(state.importName));
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Content/<name>.mhpuppet and Content/<name>_atlas.png are written, over any that are there.");
        }
        ImGui::Checkbox("Keep the rig", &state.keepRig);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("When a puppet of that name is there: the new one takes its parameters, deformers,\nexpressions and life, and each piece of the same name its keys and forms. A layer\nthat did not move keeps its mesh as it was. Off: it starts with no rig.");
        }
        if (ImGui::Button("Import"))
        {
            const std::filesystem::path source = mh::pathFromUtf8(state.importSource);
            const std::string name = state.importName;
            bool plain = !name.empty();
            for (char c : name)
            {
                plain = plain && (std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-');
            }
            std::error_code ignored;
            if (!plain)
            {
                state.error = "the name is a file's: letters, digits, _ and -";
            }
            else
            {
                const mh::editor::PuppetImportResult made =
                    std::filesystem::is_directory(source, ignored)
                        ? mh::editor::importPuppetFromFolder(source, mh::contentDir(), name, 0.f, state.keepRig)
                        : mh::editor::isInochiPuppetFile(source)
                              ? mh::editor::importPuppetFromInochi(source, mh::contentDir(), name, 0.f)
                              : mh::editor::importPuppetFromPsd(source, mh::contentDir(), name, 0.f, state.keepRig);
                if (made.error.empty())
                {
                    openPuppetEditor(made.puppetFile);
                    if (made.merged)
                    {
                        // What became of the rig: worth a look when pieces went or were remeshed.
                        state.note = "Rig kept: " + std::to_string(made.kept.size()) + " pieces as they were, " +
                                     std::to_string(made.remeshed.size()) + " remeshed, " + std::to_string(made.added.size()) +
                                     " new, " + std::to_string(made.dropped.size()) + " gone";
                        for (const std::string& gone : made.dropped)
                        {
                            state.note += (gone == made.dropped.front() ? " (" : ", ") + gone;
                        }
                        state.note += made.dropped.empty() ? "." : ").";
                    }
                    reloadPuppetFile(made.puppetFile);
                    ImGui::CloseCurrentPopup();
                }
                else
                {
                    state.error = made.error;
                }
            }
        }
        ImGui::EndPopup();
    }
    if (!state.error.empty())
    {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.f, 0.45f, 0.4f, 1.f), "%s", state.error.c_str());
    }
    if (!state.note.empty())
    {
        ImGui::TextDisabled("%s", state.note.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("ok"))
        {
            state.note.clear();
        }
    }
    if (!state.asset)
    {
        ImGui::TextWrapped("No puppet is open. Open one from a Puppet's inspector (Edit puppet), or make one with New / Import.");
        ImGui::End();
        return;
    }

    // Read each time: a change puts a new document in the old one's place.
    const auto pieces = [&]() -> Json& { return state.puppet["pieces"]; };
    int selected = mh::editor::findPuppetPiece(state.puppet, state.piece);
    const float leftWidth = 250.f;
    const float rightWidth = 360.f;

    // ---- Left: the pieces, and the one worked on.
    ImGui::BeginChild("##PuppetPieces", ImVec2(leftWidth, 0.f), true);
    ImGui::TextDisabled("%d pieces (front first)", static_cast<int>(pieces().size()));
    std::vector<int> sequence(pieces().size());
    for (std::size_t p = 0; p < pieces().size(); ++p)
    {
        sequence[p] = static_cast<int>(p);
    }
    std::stable_sort(sequence.begin(), sequence.end(), [&](int a, int b) {
        return pieces()[static_cast<std::size_t>(a)].value("order", 0.f) > pieces()[static_cast<std::size_t>(b)].value("order", 0.f);
    });
    ImGui::BeginChild("##PuppetPieceList", ImVec2(0.f, ImGui::GetContentRegionAvail().y * 0.28f), true);
    for (int index : sequence)
    {
        const std::string name = pieces()[static_cast<std::size_t>(index)].value("name", "");
        ImGui::PushID(index);
        if (ImGui::Selectable(name.c_str(), index == selected))
        {
            state.piece = name;
            state.deformer.clear();
            selected = index;
            state.dragged = -1;
        }
        ImGui::PopID();
    }
    ImGui::EndChild();
    {
        // The deformers, each under the one it hangs from.
        const Json deformers = state.puppet.value("deformers", Json::array());
        ImGui::TextDisabled("%d deformers", static_cast<int>(deformers.size()));
        ImGui::BeginChild("##PuppetDeformerList", ImVec2(0.f, ImGui::GetContentRegionAvail().y * 0.22f), true);
        for (std::size_t d = 0; d < deformers.size(); ++d)
        {
            const std::string name = deformers[d].value("name", "");
            int depth = 0;
            for (std::string above = deformers[d].value("parent", ""); !above.empty() && depth < 16; ++depth)
            {
                const int at = mh::editor::findPuppetDeformer(state.puppet, above);
                above = at >= 0 ? deformers[static_cast<std::size_t>(at)].value("parent", "") : std::string();
            }
            ImGui::PushID(1000 + static_cast<int>(d));
            ImGui::Indent(10.f * static_cast<float>(depth) + 0.01f);
            const std::string label = std::string(deformers[d].value("type", "rotation") == "warp" ? "# " : "o ") + name;
            if (ImGui::Selectable(label.c_str(), name == state.deformer))
            {
                state.deformer = name;
                state.piece.clear();
                selected = -1;
                state.dragged = -1;
                state.mode = 0;
            }
            ImGui::Unindent(10.f * static_cast<float>(depth) + 0.01f);
            ImGui::PopID();
        }
        ImGui::EndChild();
        ImGui::SetNextItemWidth(90.f);
        ImGui::InputTextWithHint("##NewDeformer", "name", state.deformerName, sizeof(state.deformerName));
        for (int kind = 0; kind < 2; ++kind)
        {
            ImGui::SameLine();
            if (!ImGui::SmallButton(kind == 0 ? "+ Rotation" : "+ Warp"))
            {
                if (ImGui::IsItemHovered())
                {
                    ImGui::SetTooltip(kind == 0 ? "A hinge: what hangs from it turns and scales about a point.\nMade at the middle of the piece that is picked."
                                                : "A sheet: what hangs from it is bent by a grid of points.\nMade around the piece that is picked.");
                }
                continue;
            }
            // Around the piece that is picked, or the middle of the canvas.
            float box[4] = {state.asset->width() * 0.25f, state.asset->height() * 0.25f, state.asset->width() * 0.5f, state.asset->height() * 0.5f};
            if (selected >= 0)
            {
                pieceBox(pieces()[static_cast<std::size_t>(selected)], box);
            }
            std::string name = state.deformerName;
            for (int n = 1; name.empty() || mh::editor::findPuppetDeformer(state.puppet, name) >= 0; ++n)
            {
                name = std::string(kind == 0 ? "rotation " : "warp ") + std::to_string(n);
            }
            const float pivot[2] = {box[0] + box[2] * 0.5f, box[1] + box[3] * 0.5f};
            const float bounds[4] = {box[0] - box[2] * 0.1f, box[1] - box[3] * 0.1f, box[2] * 1.2f, box[3] * 1.2f};
            if (change(state, true, [&](Json& puppet, std::string& error) {
                    return mh::editor::puppetAddDeformer(puppet, name, kind == 0 ? "rotation" : "warp", "", pivot, bounds, 2, 2, error);
                }))
            {
                state.deformer = name;
                state.piece.clear();
                selected = -1;
                state.mode = 0;
                state.deformerName[0] = '\0';
            }
        }
        ImGui::Separator();
    }
    if (selected >= 0)
    {
        const Json piece = pieces()
[static_cast<std::size_t>(selected)];
        const std::string name = state.piece;
        ImGui::TextDisabled("%d vertices, %d triangles", static_cast<int>(piece.value("vertices", Json::array()).size() / 2),
            static_cast<int>(piece.value("indices", Json::array()).size() / 3));
        {
            std::string to;
            if (renameField(state, "Name##piece", "piece:" + name, name, to))
            {
                if (change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetRenamePiece(puppet, name, to, error); }))
                {
                    state.piece = to;
                }
            }
            ImGui::SameLine();
            if (ImGui::SmallButton("Remove##piece"))
            {
                if (change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetRemovePiece(puppet, name, error); }))
                {
                    state.piece.clear();
                    ImGui::EndChild();
                    ImGui::SameLine();
                    ImGui::End();
                    return;
                }
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Takes the piece away, and out of what other pieces are cut to. Ctrl+Z brings it back.");
            }
        }
        {
            const std::string above = piece.value("parent", "");
            ImGui::SetNextItemWidth(150.f);
            if (ImGui::BeginCombo("Hangs from", above.empty() ? "(nothing)" : above.c_str()))
            {
                if (ImGui::Selectable("(nothing)", above.empty()) && !above.empty())
                {
                    change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetParent(puppet, false, name, "", error); });
                }
                for (const auto& deformer : state.puppet.value("deformers", Json::array()))
                {
                    const std::string deformerName = deformer.value("name", "");
                    if (ImGui::Selectable(deformerName.c_str(), deformerName == above) && deformerName != above)
                    {
                        change(state, true, [&](Json& puppet, std::string& error) {
                            return mh::editor::puppetSetParent(puppet, false, name, deformerName, error);
                        });
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The deformer that moves this piece. At rest a deformer changes nothing, so hanging a piece does not move it.");
            }
            // The pieces it is cut to: a pupil to the white of its eye.
            std::vector<std::string> clips;
            for (const auto& clip : piece.value("clip", Json::array()))
            {
                clips.push_back(clip.is_string() ? clip.get<std::string>() : std::string());
            }
            std::string shownClips = clips.empty() ? "(not cut)" : clips[0] + (clips.size() > 1 ? ", ..." : "");
            ImGui::SetNextItemWidth(150.f);
            if (ImGui::BeginCombo("Cut to", shownClips.c_str()))
            {
                for (const auto& other : state.puppet["pieces"])
                {
                    const std::string otherName = other.value("name", "");
                    if (otherName == name)
                    {
                        continue;
                    }
                    const auto found = std::find(clips.begin(), clips.end(), otherName);
                    bool on = found != clips.end();
                    if (ImGui::Checkbox(otherName.c_str(), &on))
                    {
                        std::vector<std::string> wanted = clips;
                        if (on)
                        {
                            wanted.push_back(otherName);
                        }
                        else
                        {
                            wanted.erase(std::find(wanted.begin(), wanted.end(), otherName));
                        }
                        change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetSetClip(puppet, name, wanted, error); });
                        break;
                    }
                }
                ImGui::EndCombo();
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Only what is inside the meshes of those pieces is drawn: a pupil inside the white of its eye.");
            }
        }
        std::string between;
        const int form = formAtValues(state, piece, between);
        // Order and opacity, of the form the parameters are on.
        ImGui::BeginDisabled(form < 0);
        const Json forms = piece.value("forms", Json::array());
        const Json formNow = form >= 0 && static_cast<std::size_t>(form) < forms.size() ? forms[static_cast<std::size_t>(form)] : Json::object();
        float order = formNow.value("order", piece.value("order", 0.f));
        float opacity = formNow.value("opacity", piece.value("opacity", 1.f));
        const bool orderEdited = ImGui::DragFloat("Order", &order, 1.f);
        if (ImGui::IsItemActivated())
        {
            remember(state);
        }
        if (orderEdited)
        {
            change(state, false, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetPieceForm(puppet, name, form, nullptr, nullptr, &order, error);
            });
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("A higher order is drawn over a lower one. It is of the form the parameters are on,\nso a piece can come to the front at a key.");
        }
        const bool opacityEdited = ImGui::SliderFloat("Opacity", &opacity, 0.f, 1.f);
        if (ImGui::IsItemActivated())
        {
            remember(state);
        }
        if (opacityEdited)
        {
            change(state, false, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetPieceForm(puppet, name, form, nullptr, &opacity, nullptr, error);
            });
        }
        ImGui::EndDisabled();

        ImGui::Separator();
        ImGui::TextDisabled("Mesh");
        ImGui::SetNextItemWidth(90.f);
        ImGui::InputInt("Cell", &state.cell, 4, 16);
        state.cell = std::clamp(state.cell, 0, 512);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The side of a cell of the automatic mesh, in pixels. 0: about eight cells along the longer side.");
        }
        ImGui::SameLine();
        if (ImGui::Button("Remesh"))
        {
            change(state, true, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetRemeshPiece(puppet, state.atlas, name, state.cell, error);
            });
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Makes the mesh again from the picture. The piece's forms go back to rest:\nthey were of the old mesh's vertices.");
        }

        ImGui::Separator();
        ImGui::TextDisabled("Keys");
        drawKeys(state, piece, [&](const std::vector<std::string>& parameters, const std::vector<std::vector<float>>& points) {
            change(state, true, [&](Json& puppet, std::string& error) {
                return mh::editor::puppetSetPieceKeys(puppet, name, parameters, points, error);
            });
        });
        if (form < 0)
        {
            ImGui::TextWrapped("'%s' is between keys: click a key to shape its form.", between.c_str());
        }
    }
    else
    {
        drawDeformerPanel(state);
    }
    ImGui::EndChild();
    ImGui::SameLine();

    // ---- The canvas.
    const float canvasWidth = std::max(100.f, ImGui::GetContentRegionAvail().x - rightWidth - ImGui::GetStyle().ItemSpacing.x);
    ImGui::BeginChild("##PuppetCanvas", ImVec2(canvasWidth, 0.f), true, ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::GetContentRegionAvail();
    ImGui::InvisibleButton("##PuppetCanvasArea", ImVec2(std::max(size.x, 1.f), std::max(size.y, 1.f)),
        ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
    const bool hovered = ImGui::IsItemHovered();
    const bool active = ImGui::IsItemActive();
    ImDrawList* draw = ImGui::GetWindowDrawList();
    draw->PushClipRect(origin, ImVec2(origin.x + size.x, origin.y + size.y), true);
    draw->AddRectFilled(origin, ImVec2(origin.x + size.x, origin.y + size.y), IM_COL32(4, 4, 6, 255));
    const float canvasW = state.asset->width();
    const float canvasH = state.asset->height();
    if (state.zoom <= 0.f)
    {
        state.zoom = std::max(0.01f, std::min(size.x / canvasW, size.y / canvasH) * 0.95f);
        state.pan[0] = canvasW * 0.5f - size.x * 0.5f / state.zoom;
        state.pan[1] = canvasH * 0.5f - size.y * 0.5f / state.zoom;
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (hovered && io.MouseWheel != 0.f)
    {
        // About the pointer.
        const float before[2] = {state.pan[0] + (io.MousePos.x - origin.x) / state.zoom, state.pan[1] + (io.MousePos.y - origin.y) / state.zoom};
        state.zoom = std::clamp(state.zoom * std::pow(1.15f, io.MouseWheel), 0.02f, 40.f);
        state.pan[0] = before[0] - (io.MousePos.x - origin.x) / state.zoom;
        state.pan[1] = before[1] - (io.MousePos.y - origin.y) / state.zoom;
    }
    if (active && (ImGui::IsMouseDragging(ImGuiMouseButton_Middle, 0.f) || (state.mode == 0 && ImGui::IsMouseDragging(ImGuiMouseButton_Right, 0.f))))
    {
        state.pan[0] -= io.MouseDelta.x / state.zoom;
        state.pan[1] -= io.MouseDelta.y / state.zoom;
    }
    const auto toScreen = [&](float x, float y) {
        return ImVec2(origin.x + (x - state.pan[0]) * state.zoom, origin.y + (y - state.pan[1]) * state.zoom);
    };
    const float pointer[2] = {state.pan[0] + (io.MousePos.x - origin.x) / state.zoom, state.pan[1] + (io.MousePos.y - origin.y) / state.zoom};
    draw->AddRect(toScreen(0.f, 0.f), toScreen(canvasW, canvasH), IM_COL32(26, 28, 35, 255));

    // In Mesh the puppet is shown at rest: the mesh at rest is what is worked on.
    std::vector<float> shown = state.values;
    if (state.play && state.mode == 0)
    {
        // The puppet as a rig moves it: the sliders are what the game set, and over them
        // its expressions and what it does by itself. It looks at the pointer.
        if (!state.rig)
        {
            state.rig = std::make_unique<mh::ExpressionRig>();
            for (const mh::ExpressionParameter& parameter : state.asset->parameters())
            {
                state.rig->addParameter(parameter.name, parameter.minimum, parameter.maximum, parameter.rest);
            }
            state.rig->setExpressions(state.asset->expressions());
            std::string ignored;
            if (!state.asset->life().empty())
            {
                state.rig->setLifeJson(state.asset->life(), ignored);
            }
        }
        for (std::size_t p = 0; p < state.values.size(); ++p)
        {
            state.rig->setParameter(state.asset->parameters()[p].name, state.values[p]);
        }
        if (hovered)
        {
            state.rig->setLook(
                std::clamp((io.MousePos.x - origin.x - size.x * 0.5f) / (size.x * 0.5f), -1.f, 1.f),
                std::clamp(-(io.MousePos.y - origin.y - size.y * 0.5f) / (size.y * 0.5f), -1.f, 1.f));
        }
        else
        {
            state.rig->clearLook();
        }
        state.rig->setVoice(state.voice);
        state.rig->advance(std::min(io.DeltaTime, 0.1f));
        for (std::size_t p = 0; p < shown.size(); ++p)
        {
            shown[p] = state.rig->valueAt(state.rig->findParameter(state.asset->parameters()[p].name));
        }
    }
    if (state.mode == 1)
    {
        for (std::size_t p = 0; p < shown.size(); ++p)
        {
            shown[p] = state.asset->parameters()[p].rest;
        }
    }
    mh::PuppetPose pose;
    state.asset->evaluate(shown.data(), shown.size(), pose);
    if (state.texture != 0)
    {
        draw->PushTextureID(static_cast<ImTextureID>(state.texture));
        // ImGui cannot multiply or add: the pieces that shade by multiplying and the ones
        // that add light are left out here.
        std::vector<bool> drawn(pose.indices.size(), true);
        for (const mh::PuppetRun& run : pose.runs)
        {
            for (std::uint32_t k = 0; run.blend != mh::PuppetBlend::Normal && k < run.indexCount; ++k)
            {
                drawn[run.indexOffset + k] = false;
            }
        }
        for (std::size_t i = 0; i + 2 < pose.indices.size(); i += 3)
        {
            if (!drawn[i])
            {
                continue;
            }
            draw->PrimReserve(3, 3);
            for (int corner = 0; corner < 3; ++corner)
            {
                const mh::Vertex& vertex = pose.vertices[pose.indices[i + static_cast<std::size_t>(corner)]];
                draw->PrimWriteIdx(static_cast<ImDrawIdx>(draw->_VtxCurrentIdx));
                // A shape's colour is in its vertices, over the atlas's white point.
                const auto channel = [](float value) { return static_cast<int>(std::clamp(value, 0.f, 1.f) * 255.f + 0.5f); };
                draw->PrimWriteVtx(toScreen(vertex.position.x, vertex.position.y), ImVec2(vertex.texCoord.x, vertex.texCoord.y),
                    IM_COL32(channel(vertex.color.x), channel(vertex.color.y), channel(vertex.color.z),
                        static_cast<int>(std::clamp(vertex.alpha, 0.f, 1.f) * 255.f)));
            }
        }
        draw->PopTextureID();
    }
    // The origin: where the node is.
    const ImVec2 at = toScreen(state.asset->originX(), state.asset->originY());
    draw->AddLine(ImVec2(at.x - 8.f, at.y), ImVec2(at.x + 8.f, at.y), IM_COL32(255, 200, 60, 255));
    draw->AddLine(ImVec2(at.x, at.y - 8.f), ImVec2(at.x, at.y + 8.f), IM_COL32(255, 200, 60, 255));

    if (selected >= 0)
    {
        const Json piece = pieces()[static_cast<std::size_t>(selected)];
        const std::string name = state.piece;
        std::vector<float> points;
        state.asset->shapePiece(selected, shown.data(), shown.size(), points);
        const Json indices = piece.value("indices", Json::array());
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3)
        {
            ImVec2 corners[3];
            bool whole = true;
            for (int corner = 0; corner < 3; ++corner)
            {
                const std::size_t v = indices[i + static_cast<std::size_t>(corner)].get<std::size_t>();
                whole = whole && v * 2 + 1 < points.size();
                if (whole)
                {
                    corners[corner] = toScreen(points[v * 2], points[v * 2 + 1]);
                }
            }
            if (whole)
            {
                draw->AddTriangle(corners[0], corners[1], corners[2], IM_COL32(90, 200, 255, 150));
            }
        }
        // The vertex under the pointer.
        int under = -1;
        float nearest = 9.f * 9.f;
        for (std::size_t v = 0; v * 2 + 1 < points.size(); ++v)
        {
            const ImVec2 p = toScreen(points[v * 2], points[v * 2 + 1]);
            const float distance = (p.x - io.MousePos.x) * (p.x - io.MousePos.x) + (p.y - io.MousePos.y) * (p.y - io.MousePos.y);
            if (hovered && distance < nearest)
            {
                nearest = distance;
                under = static_cast<int>(v);
            }
        }
        for (std::size_t v = 0; v * 2 + 1 < points.size(); ++v)
        {
            const ImVec2 p = toScreen(points[v * 2], points[v * 2 + 1]);
            const bool hot = static_cast<int>(v) == under || static_cast<int>(v) == state.dragged;
            draw->AddRectFilled(ImVec2(p.x - 3.f, p.y - 3.f), ImVec2(p.x + 3.f, p.y + 3.f),
                hot ? IM_COL32(255, 230, 90, 255) : IM_COL32(255, 255, 255, 230));
        }
        std::string between;
        const int form = state.mode == 0 ? formAtValues(state, piece, between) : 0;
        if (state.mode == 0 && state.brush > 0.f && hovered && form >= 0)
        {
            draw->AddCircle(io.MousePos, state.brush * state.zoom, IM_COL32(255, 230, 90, 120), 48);
        }

        if (state.play)
        {
            // Playing is for looking: nothing is shaped while it moves by itself.
            state.dragged = -1;
        }
        else if (state.mode == 0)
        {
            // Forms: drag a vertex, and with a brush the ones near it.
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && under >= 0 && form >= 0)
            {
                state.dragged = under;
                state.dragSaved = false;
                state.dragFrom = formVertices(piece, form);
                state.dragStart[0] = pointer[0];
                state.dragStart[1] = pointer[1];
                state.dragWeight.assign(points.size() / 2, 0.f);
                for (std::size_t v = 0; v < state.dragWeight.size(); ++v)
                {
                    const float dx = points[v * 2] - points[static_cast<std::size_t>(under) * 2];
                    const float dy = points[v * 2 + 1] - points[static_cast<std::size_t>(under) * 2 + 1];
                    const float away = std::sqrt(dx * dx + dy * dy);
                    if (static_cast<int>(v) == under)
                    {
                        state.dragWeight[v] = 1.f;
                    }
                    else if (state.brush > 0.f && away < state.brush)
                    {
                        const float falloff = 1.f - away / state.brush;
                        state.dragWeight[v] = falloff * falloff * (3.f - 2.f * falloff);
                    }
                }
            }
            if (state.dragged >= 0 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && form >= 0 && state.dragFrom.size() == points.size())
            {
                const float moved[2] = {pointer[0] - state.dragStart[0], pointer[1] - state.dragStart[1]};
                if (moved[0] != 0.f || moved[1] != 0.f || state.dragSaved)
                {
                    // A piece that hangs from deformers is drawn turned and bent: the move
                    // on the canvas is taken back through them, to the form's own space.
                    const int parent = state.asset->pieces()[static_cast<std::size_t>(selected)].parent;
                    std::vector<float> vertices = state.dragFrom;
                    for (std::size_t v = 0; v < state.dragWeight.size(); ++v)
                    {
                        if (state.dragWeight[v] <= 0.f)
                        {
                            continue;
                        }
                        float along[2] = {moved[0], moved[1]};
                        if (parent >= 0)
                        {
                            const float x = state.dragFrom[v * 2];
                            const float y = state.dragFrom[v * 2 + 1];
                            float p0[2] = {x, y};
                            float px[2] = {x + 1.f, y};
                            float py[2] = {x, y + 1.f};
                            state.asset->deformPoint(parent, shown.data(), shown.size(), p0[0], p0[1]);
                            state.asset->deformPoint(parent, shown.data(), shown.size(), px[0], px[1]);
                            state.asset->deformPoint(parent, shown.data(), shown.size(), py[0], py[1]);
                            const float a = px[0] - p0[0];
                            const float b = py[0] - p0[0];
                            const float c = px[1] - p0[1];
                            const float d = py[1] - p0[1];
                            const float det = a * d - b * c;
                            if (std::abs(det) > 1.0e-6f)
                            {
                                along[0] = (d * moved[0] - b * moved[1]) / det;
                                along[1] = (-c * moved[0] + a * moved[1]) / det;
                            }
                        }
                        vertices[v * 2] += along[0] * state.dragWeight[v];
                        vertices[v * 2 + 1] += along[1] * state.dragWeight[v];
                    }
                    const bool first = !state.dragSaved;
                    if (change(state, first, [&](Json& puppet, std::string& error) {
                            return mh::editor::puppetSetPieceForm(puppet, name, form, &vertices, nullptr, nullptr, error);
                        }))
                    {
                        state.dragSaved = true;
                    }
                }
            }
            else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                state.dragged = -1;
            }
        }
        else
        {
            // Mesh: the vertices of the mesh at rest.
            std::vector<float> rest = formVertices(piece, -1);
            const auto setVertices = [&](const std::vector<float>& vertices) {
                change(state, true, [&](Json& puppet, std::string& error) {
                    return mh::editor::puppetSetPieceVertices(puppet, state.texture != 0 ? &state.atlas : nullptr, name, vertices, error);
                });
            };
            if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right) && under >= 0 && rest.size() > 6)
            {
                rest.erase(rest.begin() + under * 2, rest.begin() + under * 2 + 2);
                setVertices(rest);
            }
            else if (hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            {
                if (under >= 0)
                {
                    state.dragged = under;
                }
                else
                {
                    // A new vertex where the pointer is. A piece under deformers is shown
                    // at rest here, so the canvas is the mesh's own space.
                    rest.push_back(pointer[0]);
                    rest.push_back(pointer[1]);
                    setVertices(rest);
                }
            }
            if (state.dragged >= 0 && static_cast<std::size_t>(state.dragged) * 2 + 1 < rest.size())
            {
                if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
                {
                    // Shown where it will go; the triangles are made when it is let go.
                    const ImVec2 from = toScreen(rest[static_cast<std::size_t>(state.dragged) * 2], rest[static_cast<std::size_t>(state.dragged) * 2 + 1]);
                    draw->AddLine(from, io.MousePos, IM_COL32(255, 230, 90, 200));
                    draw->AddCircleFilled(io.MousePos, 4.f, IM_COL32(255, 230, 90, 255));
                }
                else
                {
                    const float dx = pointer[0] - rest[static_cast<std::size_t>(state.dragged) * 2];
                    const float dy = pointer[1] - rest[static_cast<std::size_t>(state.dragged) * 2 + 1];
                    if (dx * dx + dy * dy > 0.25f)
                    {
                        rest[static_cast<std::size_t>(state.dragged) * 2] = pointer[0];
                        rest[static_cast<std::size_t>(state.dragged) * 2 + 1] = pointer[1];
                        setVertices(rest);
                    }
                    state.dragged = -1;
                }
            }
            else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            {
                state.dragged = -1;
            }
        }
    }
    // ---- The deformer worked on: its hinge and its turn, or its grid.
    const int deformerIndex = mh::editor::findPuppetDeformer(state.puppet, state.deformer);
    if (deformerIndex >= 0 && static_cast<std::size_t>(deformerIndex) < state.asset->deformers().size())
    {
        const Json entry = state.puppet["deformers"][static_cast<std::size_t>(deformerIndex)];
        const std::string name = state.deformer;
        const mh::PuppetDeformer made = state.asset->deformers()[static_cast<std::size_t>(deformerIndex)];
        mh::PuppetDeformerForm posed;
        state.asset->poseDeformer(deformerIndex, shown.data(), shown.size(), posed);
        std::string between;
        const int form = formAtValues(state, entry, between);
        const bool keyed = !made.keys.parameters.empty();
        const bool canShape = keyed && form >= 0 && !state.play;
        // Where a point of its own space is drawn: through the deformers above it.
        const auto through = [&](float x, float y) {
            state.asset->deformPoint(made.parent, shown.data(), shown.size(), x, y);
            return toScreen(x, y);
        };
        const auto close = [&](const ImVec2& p) {
            return hovered && (p.x - io.MousePos.x) * (p.x - io.MousePos.x) + (p.y - io.MousePos.y) * (p.y - io.MousePos.y) < 11.f * 11.f;
        };
        const ImU32 colour = IM_COL32(255, 150, 40, 255);
        if (made.kind == mh::PuppetDeformerKind::Rotation)
        {
            const float radians = posed.angle * 3.14159265f / 180.f;
            const float reach = 70.f / state.zoom;
            const ImVec2 hinge = through(posed.pivot[0], posed.pivot[1]);
            const ImVec2 handle = through(posed.pivot[0] + std::sin(radians) * reach, posed.pivot[1] - std::cos(radians) * reach);
            draw->AddLine(hinge, handle, colour, 2.f);
            draw->AddCircle(hinge, 8.f, colour, 24, 2.f);
            draw->AddCircleFilled(handle, 6.f, canShape ? colour : IM_COL32(120, 90, 60, 255));
            if (!state.play && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && state.dragKind == 0)
            {
                if (close(handle) && canShape)
                {
                    state.dragKind = 2;
                    // The form's angle, and where the pointer was round the hinge.
                    state.dragFrom = {posed.angle, std::atan2(io.MousePos.x - hinge.x, -(io.MousePos.y - hinge.y)) * 180.f / 3.14159265f};
                    remember(state);
                }
                else if (close(hinge) && (canShape || !keyed))
                {
                    state.dragKind = 1;
                    const Json rest = entry.value("pivot", Json::array({0.f, 0.f}));
                    state.dragFrom = keyed ? std::vector<float>{posed.pivot[0], posed.pivot[1]}
                                           : std::vector<float>{rest[0].get<float>(), rest[1].get<float>()};
                    state.dragStart[0] = pointer[0];
                    state.dragStart[1] = pointer[1];
                    remember(state);
                }
            }
            if (state.dragKind == 2 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && state.dragFrom.size() == 2)
            {
                const float now = std::atan2(io.MousePos.x - hinge.x, -(io.MousePos.y - hinge.y)) * 180.f / 3.14159265f;
                float turn = now - state.dragFrom[1];
                turn = turn > 180.f ? turn - 360.f : (turn < -180.f ? turn + 360.f : turn);
                const float angle = state.dragFrom[0] + turn;
                state.dragFrom[0] = angle;
                state.dragFrom[1] = now;
                if (turn != 0.f)
                {
                    change(state, false, [&](Json& puppet, std::string& error) {
                        return mh::editor::puppetSetDeformerForm(puppet, name, form, nullptr, &angle, nullptr, nullptr, error);
                    });
                }
            }
            else if (state.dragKind == 1 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && state.dragFrom.size() == 2)
            {
                const float moved[2] = {pointer[0] - state.dragStart[0], pointer[1] - state.dragStart[1]};
                float along[2];
                moveBack(*state.asset, made.parent, shown, state.dragFrom[0], state.dragFrom[1], moved, along);
                const float pivot[2] = {state.dragFrom[0] + along[0], state.dragFrom[1] + along[1]};
                if (moved[0] != 0.f || moved[1] != 0.f)
                {
                    change(state, false, [&](Json& puppet, std::string& error) {
                        // With keys the hinge of this form is put there, and what hangs goes
                        // with it; with none, the hinge itself is moved.
                        return keyed ? mh::editor::puppetSetDeformerForm(puppet, name, form, pivot, nullptr, nullptr, nullptr, error)
                                     : mh::editor::puppetSetDeformerRest(puppet, name, pivot, nullptr, nullptr, nullptr, error);
                    });
                }
            }
        }
        else
        {
            const int stride = made.columns + 1;
            const std::size_t count = posed.points.size() / 2;
            std::vector<ImVec2> at(count);
            for (std::size_t p = 0; p < count; ++p)
            {
                at[p] = through(posed.points[p * 2], posed.points[p * 2 + 1]);
            }
            for (int row = 0; row <= made.rows; ++row)
            {
                for (int column = 0; column <= made.columns; ++column)
                {
                    const std::size_t p = static_cast<std::size_t>(row * stride + column);
                    if (column < made.columns && p + 1 < count)
                    {
                        draw->AddLine(at[p], at[p + 1], colour, 1.5f);
                    }
                    if (row < made.rows && p + static_cast<std::size_t>(stride) < count)
                    {
                        draw->AddLine(at[p], at[p + static_cast<std::size_t>(stride)], colour, 1.5f);
                    }
                }
            }
            int under = -1;
            for (std::size_t p = 0; p < count; ++p)
            {
                if (close(at[p]))
                {
                    under = static_cast<int>(p);
                }
            }
            for (std::size_t p = 0; p < count; ++p)
            {
                const bool hot = static_cast<int>(p) == under || (state.dragKind == 3 && static_cast<int>(p) == state.dragged);
                draw->AddRectFilled(ImVec2(at[p].x - 4.f, at[p].y - 4.f), ImVec2(at[p].x + 4.f, at[p].y + 4.f),
                    hot ? IM_COL32(255, 230, 90, 255) : (canShape ? colour : IM_COL32(120, 90, 60, 255)));
            }
            if (canShape && state.brush > 0.f && hovered)
            {
                draw->AddCircle(io.MousePos, state.brush * state.zoom, IM_COL32(255, 230, 90, 120), 48);
            }
            if (canShape && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && under >= 0 && state.dragKind == 0)
            {
                state.dragKind = 3;
                state.dragged = under;
                state.dragFrom = posed.points;
                state.dragStart[0] = pointer[0];
                state.dragStart[1] = pointer[1];
                state.dragWeight.assign(count, 0.f);
                for (std::size_t p = 0; p < count; ++p)
                {
                    const float dx = posed.points[p * 2] - posed.points[static_cast<std::size_t>(under) * 2];
                    const float dy = posed.points[p * 2 + 1] - posed.points[static_cast<std::size_t>(under) * 2 + 1];
                    const float away = std::sqrt(dx * dx + dy * dy);
                    if (static_cast<int>(p) == under)
                    {
                        state.dragWeight[p] = 1.f;
                    }
                    else if (state.brush > 0.f && away < state.brush)
                    {
                        const float falloff = 1.f - away / state.brush;
                        state.dragWeight[p] = falloff * falloff * (3.f - 2.f * falloff);
                    }
                }
                remember(state);
            }
            if (state.dragKind == 3 && ImGui::IsMouseDown(ImGuiMouseButton_Left) && state.dragFrom.size() == posed.points.size() &&
                state.dragWeight.size() == count)
            {
                const float moved[2] = {pointer[0] - state.dragStart[0], pointer[1] - state.dragStart[1]};
                if (moved[0] != 0.f || moved[1] != 0.f)
                {
                    std::vector<float> points = state.dragFrom;
                    for (std::size_t p = 0; p < count; ++p)
                    {
                        if (state.dragWeight[p] <= 0.f)
                        {
                            continue;
                        }
                        float along[2];
                        moveBack(*state.asset, made.parent, shown, state.dragFrom[p * 2], state.dragFrom[p * 2 + 1], moved, along);
                        points[p * 2] += along[0] * state.dragWeight[p];
                        points[p * 2 + 1] += along[1] * state.dragWeight[p];
                    }
                    change(state, false, [&](Json& puppet, std::string& error) {
                        return mh::editor::puppetSetDeformerForm(puppet, name, form, nullptr, nullptr, nullptr, &points, error);
                    });
                }
            }
        }
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            if (state.dragKind != 0)
            {
                state.dragged = -1;
            }
            state.dragKind = 0;
        }
    }
    else
    {
        state.dragKind = 0;
    }
    draw->PopClipRect();
    ImGui::EndChild();
    ImGui::SameLine();

    // ---- Right: the parameters.
    ImGui::BeginChild("##PuppetParameters", ImVec2(0.f, 0.f), true);
    ImGui::TextDisabled("Parameters");
    std::vector<std::string> selectedKeys;
    std::vector<std::vector<float>> selectedPoints;
    if (selected >= 0)
    {
        pieceKeys(pieces()[static_cast<std::size_t>(selected)], selectedKeys, selectedPoints);
    }
    std::string removed;
    for (std::size_t p = 0; p < state.asset->parameters().size(); ++p)
    {
        const mh::ExpressionParameter parameter = state.asset->parameters()[p];
        ImGui::PushID(static_cast<int>(p));
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 70.f);
        if (ImGui::SliderFloat("##value", &state.values[p], parameter.minimum, parameter.maximum, (parameter.name + " %.2f").c_str()))
        {
            // Near a key of the piece worked on, it goes onto it: forms are shaped on keys.
            for (std::size_t k = 0; k < selectedKeys.size(); ++k)
            {
                if (selectedKeys[k] != parameter.name)
                {
                    continue;
                }
                for (float point : selectedPoints[k])
                {
                    if (std::abs(point - state.values[p]) < (parameter.maximum - parameter.minimum) * 0.03f)
                    {
                        state.values[p] = point;
                    }
                }
            }
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("R"))
        {
            state.values[p] = parameter.rest;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Back to its rest.");
        }
        ImGui::SameLine();
        if (ImGui::SmallButton("..."))
        {
            ImGui::OpenPopup("PuppetParameterEdit");
        }
        if (ImGui::BeginPopup("PuppetParameterEdit"))
        {
            float ends[3] = {parameter.minimum, parameter.maximum, parameter.rest};
            ImGui::TextUnformatted(parameter.name.c_str());
            bool edited = ImGui::InputFloat("Min", &ends[0], 0.f, 0.f, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
            edited |= ImGui::InputFloat("Max", &ends[1], 0.f, 0.f, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
            edited |= ImGui::InputFloat("Rest", &ends[2], 0.f, 0.f, "%.3f", ImGuiInputTextFlags_EnterReturnsTrue);
            if (edited)
            {
                change(state, true, [&](Json& puppet, std::string& error) {
                    return mh::editor::puppetSetParameter(puppet, parameter.name, ends[0], ends[1], ends[2], error);
                });
            }
            std::string to;
            if (renameField(state, "Name", "parameter:" + parameter.name, parameter.name, to))
            {
                change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetRenameParameter(puppet, parameter.name, to, error); });
                ImGui::CloseCurrentPopup();
            }
            if (ImGui::Button("Remove parameter"))
            {
                removed = parameter.name;
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
    }
    if (!removed.empty())
    {
        change(state, true, [&](Json& puppet, std::string& error) { return mh::editor::puppetRemoveParameter(puppet, removed, error); });
    }
    ImGui::Separator();
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x - 60.f);
    const bool entered = ImGui::InputTextWithHint("##NewParameter", "new parameter", state.parameterName, sizeof(state.parameterName),
        ImGuiInputTextFlags_EnterReturnsTrue);
    ImGui::SameLine();
    if ((ImGui::Button("Add") || entered) && state.parameterName[0] != '\0')
    {
        const std::string name = state.parameterName;
        if (change(state, true, [&](Json& puppet, std::string& error) {
                for (const auto& existing : puppet.value("parameters", Json::array()))
                {
                    if (existing.value("name", "") == name)
                    {
                        error = "there is a parameter '" + name + "' already";
                        return false;
                    }
                }
                return mh::editor::puppetSetParameter(puppet, name, 0.f, 1.f, 0.f, error);
            }))
        {
            state.parameterName[0] = '\0';
        }
    }
    if (ImGui::CollapsingHeader("Expressions"))
    {
        drawExpressions(state);
    }
    if (ImGui::CollapsingHeader("By itself"))
    {
        drawLife(state);
    }
    if (ImGui::CollapsingHeader("Try it", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::Checkbox("Play", &state.play);
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("The puppet as it is in the game: it blinks, breathes and swings, it looks at the pointer over\nthe canvas, and an expression comes on with a fade. The sliders are what the game sets.\nNothing is shaped while it plays.");
        }
        if (state.play)
        {
            ImGui::SliderFloat("Voice", &state.voice, 0.f, 1.f, "%.2f");
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("How loud a voice is, for the mouth: what a Sound on the character would give.");
            }
        }
    }
    ImGui::Spacing();
    ImGui::TextWrapped("Wheel: zoom. Middle drag (right drag in Forms): move the canvas. Ctrl+Z: undo.");
    ImGui::EndChild();

    ImGui::End();
}
