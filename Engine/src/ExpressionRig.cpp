#include "MostlyHarmless/ExpressionRig.h"

#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Sound.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>

namespace mh
{

ExpressionRig::ExpressionRig() : NodeObject(NodeObjectKind::ExpressionRig) {}

ExpressionRig::~ExpressionRig() = default;

bool buildDeformerMorph(const Mesh& mesh, const ExpressionDeformer& deformer, MeshMorph& out)
{
    out = {};
    out.name = deformer.parameter;
    const std::uint32_t count = mesh.vertexCount();
    const float radius = deformer.radius;
    if (!(radius > 0.f) || count == 0)
    {
        return false;
    }
    const Vertex* vertices = mesh.vertices();
    // The vertices inside, and how much of the movement each takes: all of it at the
    // centre, none at the rim, with no edge at either.
    constexpr std::uint32_t kOutside = 0xFFFFFFFFu;
    std::vector<std::uint32_t> slot(count, kOutside);
    std::vector<float> share;
    for (std::uint32_t v = 0; v < count; ++v)
    {
        const float part = 1.f - (vertices[v].position - deformer.center).lengthSquared() / (radius * radius);
        if (part > 0.01f)
        {
            slot[v] = static_cast<std::uint32_t>(out.vertices.size());
            out.vertices.push_back(v);
            share.push_back(part * part);
        }
    }
    if (out.vertices.empty())
    {
        return false;
    }
    // Vertices at one place are one point of the surface.
    struct Place
    {
        std::uint32_t x;
        std::uint32_t y;
        std::uint32_t z;
        bool operator==(const Place& other) const { return x == other.x && y == other.y && z == other.z; }
    };
    struct PlaceHash
    {
        std::size_t operator()(const Place& place) const
        {
            return static_cast<std::size_t>(place.x) * 73856093u ^ static_cast<std::size_t>(place.y) * 19349663u ^
                   static_cast<std::size_t>(place.z) * 83492791u;
        }
    };
    const auto bits = [](float value) {
        // The two zeros are one place.
        const float held = value == 0.f ? 0.f : value;
        std::uint32_t word = 0;
        std::memcpy(&word, &held, sizeof(word));
        return word;
    };
    std::unordered_map<Place, std::uint32_t, PlaceHash> places;
    std::vector<std::uint32_t> placeOf(out.vertices.size());
    std::vector<vector3> outward;
    for (std::size_t i = 0; i < out.vertices.size(); ++i)
    {
        const Vertex& vertex = vertices[out.vertices[i]];
        const Place key{bits(vertex.position.x), bits(vertex.position.y), bits(vertex.position.z)};
        const auto found = places.emplace(key, static_cast<std::uint32_t>(outward.size()));
        if (found.second)
        {
            outward.push_back({0.f, 0.f, 0.f});
        }
        placeOf[i] = found.first->second;
        outward[placeOf[i]] = outward[placeOf[i]] + vertex.normal;
    }
    for (vector3& normal : outward)
    {
        const float length = normal.length();
        normal = length > 1.0e-6f ? normal * (1.f / length) : vector3{0.f, 0.f, 0.f};
    }
    out.positions.resize(out.vertices.size());
    for (std::size_t i = 0; i < out.vertices.size(); ++i)
    {
        out.positions[i] = (outward[placeOf[i]] * deformer.push + deformer.shift) * share[i];
    }
    // The normals: what the triangles at each place say before and after, and the turn
    // from one to the other given to every vertex there.
    std::vector<vector3> before(outward.size(), vector3{0.f, 0.f, 0.f});
    std::vector<vector3> after(outward.size(), vector3{0.f, 0.f, 0.f});
    const std::uint32_t* indices = mesh.indices();
    const std::uint32_t indexCount = mesh.indexCount();
    for (std::uint32_t t = 0; t + 2 < indexCount; t += 3)
    {
        const std::uint32_t corner[3] = {indices[t], indices[t + 1], indices[t + 2]};
        if (corner[0] >= count || corner[1] >= count || corner[2] >= count ||
            (slot[corner[0]] == kOutside && slot[corner[1]] == kOutside && slot[corner[2]] == kOutside))
        {
            continue;
        }
        vector3 rest[3];
        vector3 moved[3];
        for (int c = 0; c < 3; ++c)
        {
            rest[c] = vertices[corner[c]].position;
            moved[c] = slot[corner[c]] == kOutside ? rest[c] : rest[c] + out.positions[slot[corner[c]]];
        }
        // By the triangle's size, as a smooth normal is.
        const vector3 restNormal = cross(rest[1] - rest[0], rest[2] - rest[0]);
        const vector3 movedNormal = cross(moved[1] - moved[0], moved[2] - moved[0]);
        for (int c = 0; c < 3; ++c)
        {
            if (slot[corner[c]] != kOutside)
            {
                const std::uint32_t place = placeOf[slot[corner[c]]];
                before[place] = before[place] + restNormal;
                after[place] = after[place] + movedNormal;
            }
        }
    }
    out.normals.assign(out.vertices.size(), vector3{0.f, 0.f, 0.f});
    for (std::size_t i = 0; i < out.vertices.size(); ++i)
    {
        const std::uint32_t place = placeOf[i];
        const float beforeLength = before[place].length();
        const float afterLength = after[place].length();
        if (beforeLength > 1.0e-12f && afterLength > 1.0e-12f)
        {
            const vector3 was = before[place] * (1.f / beforeLength);
            const vector3 is = after[place] * (1.f / afterLength);
            // A mesh that winds the other way has its triangles facing in: the turn is
            // the same seen from the side its normals are on.
            const float side = dot(was, outward[place]) < 0.f ? -1.f : 1.f;
            out.normals[i] = (is - was) * side;
        }
    }
    return true;
}

int ExpressionRig::findParameter(const std::string& name) const
{
    for (std::size_t i = 0; i < m_parameters.size(); ++i)
    {
        if (m_parameters[i].name == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int ExpressionRig::addParameter(const std::string& name, float minimum, float maximum, float rest)
{
    if (name.empty())
    {
        return -1;
    }
    if (maximum < minimum)
    {
        std::swap(minimum, maximum);
    }
    rest = std::clamp(rest, minimum, maximum);
    int index = findParameter(name);
    if (index < 0)
    {
        ExpressionParameter parameter;
        parameter.name = name;
        parameter.base = rest;
        m_parameters.push_back(parameter);
        m_values.push_back(rest);
        index = static_cast<int>(m_parameters.size()) - 1;
    }
    ExpressionParameter& parameter = m_parameters[static_cast<std::size_t>(index)];
    parameter.minimum = minimum;
    parameter.maximum = maximum;
    parameter.rest = rest;
    parameter.base = std::clamp(parameter.base, minimum, maximum);
    return index;
}

void ExpressionRig::removeParameter(const std::string& name)
{
    m_clip.clear();
    const int index = findParameter(name);
    if (index >= 0)
    {
        m_parameters.erase(m_parameters.begin() + index);
        m_values.erase(m_values.begin() + index);
    }
}

const ExpressionParameter* ExpressionRig::parameterAt(int index) const
{
    return index >= 0 && index < static_cast<int>(m_parameters.size()) ? &m_parameters[static_cast<std::size_t>(index)] : nullptr;
}

bool ExpressionRig::setParameter(const std::string& name, float value)
{
    const int index = findParameter(name);
    if (index < 0 || !(value == value))
    {
        return false;
    }
    ExpressionParameter& parameter = m_parameters[static_cast<std::size_t>(index)];
    parameter.base = std::clamp(value, parameter.minimum, parameter.maximum);
    return true;
}

float ExpressionRig::parameter(const std::string& name) const
{
    const int index = findParameter(name);
    return index < 0 ? 0.f : m_parameters[static_cast<std::size_t>(index)].base;
}

float ExpressionRig::valueAt(int index) const
{
    return index >= 0 && index < static_cast<int>(m_values.size()) ? m_values[static_cast<std::size_t>(index)] : 0.f;
}

float ExpressionRig::value(const std::string& name) const
{
    return valueAt(findParameter(name));
}

void ExpressionRig::reset()
{
    for (ExpressionParameter& parameter : m_parameters)
    {
        parameter.base = parameter.rest;
    }
}

void ExpressionRig::setExpressions(std::vector<Expression> expressions)
{
    m_expressions = std::move(expressions);
    m_active.clear();
    if (findExpression(m_expression) < 0)
    {
        m_expression.clear();
    }
}

int ExpressionRig::findExpression(const std::string& name) const
{
    for (std::size_t i = 0; i < m_expressions.size(); ++i)
    {
        if (m_expressions[i].name == name)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

bool ExpressionRig::addExpression(const std::string& name, float weight, float fade)
{
    const int index = findExpression(name);
    if (index < 0)
    {
        return false;
    }
    weight = std::clamp(weight, 0.f, 1.f);
    Active* found = nullptr;
    for (Active& active : m_active)
    {
        if (active.expression == index)
        {
            found = &active;
        }
    }
    if (!found)
    {
        if (weight <= 0.f)
        {
            return true;
        }
        m_active.push_back({});
        found = &m_active.back();
        found->expression = index;
    }
    found->target = weight;
    // With no fade it is there at the next update.
    found->speed = fade > 1.0e-4f ? 1.f / fade : 1.0e9f;
    return true;
}

void ExpressionRig::clearExpressions(float fade)
{
    for (Active& active : m_active)
    {
        active.target = 0.f;
        active.speed = fade > 1.0e-4f ? 1.f / fade : 1.0e9f;
    }
    m_expression.clear();
}

bool ExpressionRig::setExpression(const std::string& name, float fade)
{
    if (name.empty())
    {
        clearExpressions(fade);
        return true;
    }
    if (findExpression(name) < 0)
    {
        return false;
    }
    clearExpressions(fade);
    addExpression(name, 1.f, fade);
    m_expression = name;
    return true;
}

float ExpressionRig::expressionWeight(const std::string& name) const
{
    const int index = findExpression(name);
    for (const Active& active : m_active)
    {
        if (active.expression == index)
        {
            return active.weight;
        }
    }
    return 0.f;
}

void ExpressionRig::apply(Node& node)
{
    for (const auto& object : node.objects())
    {
        GameObject* drawn = object ? object->asGameObject() : nullptr;
        const Mesh* mesh = drawn ? drawn->mesh() : nullptr;
        if (!mesh)
        {
            continue;
        }
        const std::uint32_t shapes = mesh->morphCount();
        std::vector<float> weights(shapes, 0.f);
        for (std::uint32_t s = 0; s < shapes; ++s)
        {
            const std::string& name = mesh->morph(s)->name;
            int index = findParameter(name);
            if (index < 0)
            {
                index = addParameter(name, 0.f, 1.f, 0.f);
            }
            weights[s] = valueAt(index);
        }
        // The deformers as shapes of this mesh: made the first time it is met, and again
        // when it or they change.
        Soft* soft = nullptr;
        if (!m_deformers.empty())
        {
            if (m_softNext < m_soft.size() && m_soft[m_softNext].object == drawn)
            {
                soft = &m_soft[m_softNext];
            }
            for (std::size_t s = 0; s < m_soft.size() && !soft; ++s)
            {
                if (m_soft[s].object == drawn)
                {
                    soft = &m_soft[s];
                    m_softNext = s;
                }
            }
            if (!soft)
            {
                m_softNext = m_soft.size();
                m_soft.push_back({});
                soft = &m_soft.back();
                soft->object = drawn;
            }
            ++m_softNext;
            soft->met = true;
            if (soft->mesh != mesh || soft->content != mesh->contentVersion() || soft->version != m_deformerVersion || !soft->morphs ||
                soft->node != node.name())
            {
                soft->mesh = mesh;
                soft->content = mesh->contentVersion();
                soft->version = m_deformerVersion;
                soft->node = node.name();
                soft->morphs = std::make_shared<std::vector<MeshMorph>>();
                soft->deformer.clear();
                for (std::size_t d = 0; d < m_deformers.size(); ++d)
                {
                    MeshMorph morph;
                    if ((m_deformers[d].mesh.empty() || m_deformers[d].mesh == node.name()) &&
                        buildDeformerMorph(*mesh, m_deformers[d], morph))
                    {
                        soft->morphs->push_back(std::move(morph));
                        soft->deformer.push_back(static_cast<int>(d));
                    }
                }
            }
        }
        std::vector<float> softWeights(soft ? soft->deformer.size() : 0u, 0.f);
        for (std::size_t s = 0; s < softWeights.size(); ++s)
        {
            const std::size_t d = static_cast<std::size_t>(soft->deformer[s]);
            int index = findParameter(m_deformers[d].parameter);
            if (index < 0)
            {
                index = addParameter(m_deformers[d].parameter, 0.f, 1.f, 0.f);
            }
            softWeights[s] = valueAt(index);
            if (d < m_deformerVertices.size())
            {
                m_deformerVertices[d] += static_cast<int>((*soft->morphs)[s].vertices.size());
            }
        }
        // A mesh with no shape of either kind is left alone, but for the one update
        // after the deformers go, when what they had made of it is taken back.
        if (shapes == 0 && !soft && !m_softGone)
        {
            continue;
        }
        drawn->setMorphs(
            weights.data(), weights.size(), softWeights.empty() ? nullptr : soft->morphs, softWeights.data(), softWeights.size());
        if (shapes > 0 || !softWeights.empty())
        {
            ++m_meshes;
        }
    }
    for (const auto& child : node.children())
    {
        if (child)
        {
            apply(*child);
        }
    }
}

void ExpressionRig::setLife(ExpressionLife life)
{
    m_life = std::move(life);
    m_life.blinkInterval = std::max(m_life.blinkInterval, 0.2f);
    m_life.breathPeriod = std::max(m_life.breathPeriod, 0.1f);
    m_life.gazeSpeed = std::max(m_life.gazeSpeed, 0.f);
    m_life.gazeRange = std::max(m_life.gazeRange, 1.0e-3f);
    for (ExpressionSpring& spring : m_life.springs)
    {
        spring.frequency = std::clamp(spring.frequency, 0.05f, 20.f);
        spring.damping = std::clamp(spring.damping, 0.f, 2.f);
    }
    m_blinkWait = m_life.blinkInterval * 0.5f;
    m_blinkTime = -1.f;
    m_breathTime = 0.f;
    m_swings.assign(m_life.springs.size(), {});
    m_springTime = 0.f;
    m_life.lipGain = std::max(m_life.lipGain, 0.f);
    m_life.lipAttack = std::max(m_life.lipAttack, 0.f);
    m_life.lipRelease = std::max(m_life.lipRelease, 0.f);
    m_mouth = 0.f;
}

bool ExpressionRig::alive() const
{
    return !m_life.blink.empty() || !m_life.breathParameter.empty() || !m_life.gaze.empty() || !m_life.springs.empty() ||
           !m_life.lipParameter.empty();
}

bool ExpressionRig::setLifeJson(const std::string& text, std::string& error)
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_object())
    {
        error = "life must be an object";
        return false;
    }
    ExpressionLife life;
    const auto number = [&](const nlohmann::json& from, const char* key, float& out) {
        const auto found = from.find(key);
        if (found == from.end())
        {
            return true;
        }
        if (!found->is_number())
        {
            error = std::string(key) + " must be a number";
            return false;
        }
        out = found->get<float>();
        return true;
    };
    const auto named = [&](const nlohmann::json& entry, std::string& out) {
        if (!entry.is_object() || !entry.contains("parameter") || !entry["parameter"].is_string() ||
            entry["parameter"].get<std::string>().empty())
        {
            error = "each entry needs a parameter";
            return false;
        }
        out = entry["parameter"].get<std::string>();
        return true;
    };
    if (const auto blink = json.find("blink"); blink != json.end())
    {
        if (!blink->is_object() || !blink->contains("targets") || !(*blink)["targets"].is_array())
        {
            error = "blink needs targets";
            return false;
        }
        for (const auto& entry : (*blink)["targets"])
        {
            ExpressionBlinkTarget target;
            if (!named(entry, target.parameter) || !number(entry, "closed", target.closed))
            {
                return false;
            }
            life.blink.push_back(target);
        }
        if (!number(*blink, "interval", life.blinkInterval))
        {
            return false;
        }
    }
    if (const auto breath = json.find("breath"); breath != json.end())
    {
        if (!named(*breath, life.breathParameter) || !number(*breath, "amount", life.breathAmount) ||
            !number(*breath, "period", life.breathPeriod))
        {
            return false;
        }
    }
    if (const auto gaze = json.find("gaze"); gaze != json.end())
    {
        if (!gaze->is_object() || !gaze->contains("targets") || !(*gaze)["targets"].is_array())
        {
            error = "gaze needs targets";
            return false;
        }
        for (const auto& entry : (*gaze)["targets"])
        {
            ExpressionGazeTarget target;
            if (!named(entry, target.parameter) || !number(entry, "amount", target.amount))
            {
                return false;
            }
            const std::string axis = entry.value("axis", "x");
            if (axis != "x" && axis != "y")
            {
                error = "a gaze axis is x or y";
                return false;
            }
            target.axis = axis == "y" ? 1 : 0;
            life.gaze.push_back(target);
        }
        if (!number(*gaze, "speed", life.gazeSpeed) || !number(*gaze, "height", life.gazeHeight) ||
            !number(*gaze, "range", life.gazeRange))
        {
            return false;
        }
    }
    if (const auto springs = json.find("springs"); springs != json.end())
    {
        if (!springs->is_array())
        {
            error = "springs must be a list";
            return false;
        }
        for (const auto& entry : *springs)
        {
            ExpressionSpring spring;
            if (!entry.is_object() || !entry.contains("output") || !entry["output"].is_string() ||
                entry["output"].get<std::string>().empty())
            {
                error = "each spring needs an output";
                return false;
            }
            spring.output = entry["output"].get<std::string>();
            if (!number(entry, "scale", spring.scale) || !number(entry, "frequency", spring.frequency) ||
                !number(entry, "damping", spring.damping) || !number(entry, "move", spring.move))
            {
                return false;
            }
            if (const auto inputs = entry.find("inputs"); inputs != entry.end())
            {
                if (!inputs->is_array())
                {
                    error = "a spring's inputs must be a list";
                    return false;
                }
                for (const auto& input : *inputs)
                {
                    ExpressionSpringInput made;
                    if (!named(input, made.parameter) || !number(input, "weight", made.weight))
                    {
                        return false;
                    }
                    spring.inputs.push_back(made);
                }
            }
            life.springs.push_back(std::move(spring));
        }
    }
    if (const auto lip = json.find("lipSync"); lip != json.end())
    {
        if (!named(*lip, life.lipParameter) || !number(*lip, "amount", life.lipAmount) || !number(*lip, "gain", life.lipGain) ||
            !number(*lip, "floor", life.lipFloor) || !number(*lip, "attack", life.lipAttack) ||
            !number(*lip, "release", life.lipRelease))
        {
            return false;
        }
        if (const auto sound = lip->find("sound"); sound != lip->end())
        {
            if (!sound->is_string())
            {
                error = "sound must be a path";
                return false;
            }
            life.lipSound = sound->get<std::string>();
        }
    }
    setLife(std::move(life));
    return true;
}

std::string ExpressionRig::lifeJson() const
{
    nlohmann::json json = nlohmann::json::object();
    if (!m_life.blink.empty())
    {
        nlohmann::json targets = nlohmann::json::array();
        for (const ExpressionBlinkTarget& target : m_life.blink)
        {
            targets.push_back({{"parameter", target.parameter}, {"closed", target.closed}});
        }
        json["blink"] = {{"targets", targets}, {"interval", m_life.blinkInterval}};
    }
    if (!m_life.breathParameter.empty())
    {
        json["breath"] = {{"parameter", m_life.breathParameter}, {"amount", m_life.breathAmount}, {"period", m_life.breathPeriod}};
    }
    if (!m_life.gaze.empty())
    {
        nlohmann::json targets = nlohmann::json::array();
        for (const ExpressionGazeTarget& target : m_life.gaze)
        {
            targets.push_back({{"parameter", target.parameter}, {"axis", target.axis == 1 ? "y" : "x"}, {"amount", target.amount}});
        }
        json["gaze"] = {{"targets", targets}, {"speed", m_life.gazeSpeed}, {"height", m_life.gazeHeight}, {"range", m_life.gazeRange}};
    }
    if (!m_life.springs.empty())
    {
        nlohmann::json springs = nlohmann::json::array();
        for (const ExpressionSpring& spring : m_life.springs)
        {
            nlohmann::json inputs = nlohmann::json::array();
            for (const ExpressionSpringInput& input : spring.inputs)
            {
                inputs.push_back({{"parameter", input.parameter}, {"weight", input.weight}});
            }
            springs.push_back(
                {{"output", spring.output}, {"scale", spring.scale}, {"frequency", spring.frequency},
                 {"damping", spring.damping}, {"move", spring.move}, {"inputs", inputs}});
        }
        json["springs"] = springs;
    }
    if (!m_life.lipParameter.empty())
    {
        json["lipSync"] = {{"parameter", m_life.lipParameter}, {"amount", m_life.lipAmount}, {"gain", m_life.lipGain},
                           {"floor", m_life.lipFloor}, {"attack", m_life.lipAttack}, {"release", m_life.lipRelease},
                           {"sound", m_life.lipSound}};
    }
    return json.dump();
}

void ExpressionRig::setLook(float x, float y)
{
    m_lookAtPoint = false;
    m_lookWanted[0] = std::clamp(x, -1.f, 1.f);
    m_lookWanted[1] = std::clamp(y, -1.f, 1.f);
}

void ExpressionRig::lookAt(const vector3& point)
{
    m_lookAtPoint = true;
    m_lookPoint = point;
}

void ExpressionRig::clearLook()
{
    setLook(0.f, 0.f);
}

void ExpressionRig::beginClip()
{
    m_clip.clear();
}

bool ExpressionRig::setClipValue(const std::string& name, float value, float weight)
{
    const int index = findParameter(name);
    if (index < 0 || !std::isfinite(value))
    {
        return false;
    }
    weight = std::clamp(weight, 0.f, 1.f);
    for (ClipValue& said : m_clip)
    {
        if (said.parameter == index)
        {
            said.value = value;
            said.weight = weight;
            return true;
        }
    }
    m_clip.push_back({index, value, weight});
    return true;
}

void ExpressionRig::setVoice(float level)
{
    m_voiceLevel = std::isfinite(level) ? std::clamp(level, 0.f, 1.f) : 0.f;
    m_voiceHeld = true;
}

void ExpressionRig::clearVoice()
{
    m_voiceHeld = false;
    m_voiceLevel = 0.f;
}

namespace
{

// The Sound the mouth follows: the first on the node or under it.
const Sound* firstSound(const Node& node)
{
    for (const auto& object : node.objects())
    {
        if (const Sound* sound = object ? object->asSound() : nullptr)
        {
            return sound;
        }
    }
    for (const auto& child : node.children())
    {
        if (const Sound* sound = child ? firstSound(*child) : nullptr)
        {
            return sound;
        }
    }
    return nullptr;
}

// Or the one on the node at a path of names from the rig's node.
const Sound* soundAt(const Node& node, const std::string& path)
{
    const Node* at = &node;
    std::size_t from = 0;
    while (at && from < path.size())
    {
        std::size_t slash = path.find('/', from);
        if (slash == std::string::npos)
        {
            slash = path.size();
        }
        const std::string name = path.substr(from, slash - from);
        from = slash + 1;
        if (name.empty())
        {
            continue;
        }
        const Node* next = nullptr;
        for (const auto& child : at->children())
        {
            if (child && child->name() == name)
            {
                next = child.get();
                break;
            }
        }
        at = next;
    }
    if (!at)
    {
        return nullptr;
    }
    for (const auto& object : at->objects())
    {
        if (const Sound* sound = object ? object->asSound() : nullptr)
        {
            return sound;
        }
    }
    return nullptr;
}

} // namespace

void ExpressionRig::live(float dt)
{
    const auto add = [&](const std::string& name, float amount) {
        const int index = findParameter(name);
        if (index >= 0)
        {
            m_values[static_cast<std::size_t>(index)] += amount;
        }
    };
    // The blink: a quick shut, a moment shut, a slower opening.
    if (!m_life.blink.empty())
    {
        constexpr float kShut = 0.07f;
        constexpr float kHeld = 0.04f;
        constexpr float kOpen = 0.13f;
        if (m_blinkTime < 0.f)
        {
            m_blinkWait -= dt;
            if (m_blinkWait <= 0.f)
            {
                m_blinkTime = 0.f;
            }
        }
        float shut = 0.f;
        if (m_blinkTime >= 0.f)
        {
            if (m_blinkTime < kShut)
            {
                shut = m_blinkTime / kShut;
            }
            else if (m_blinkTime < kShut + kHeld)
            {
                shut = 1.f;
            }
            else
            {
                shut = std::max(0.f, 1.f - (m_blinkTime - kShut - kHeld) / kOpen);
            }
            m_blinkTime += dt;
            if (m_blinkTime >= kShut + kHeld + kOpen)
            {
                // The next one: from 0.4 to 1.6 of the interval away.
                m_blinkTime = -1.f;
                m_seed = m_seed * 1664525u + 1013904223u;
                m_blinkWait = m_life.blinkInterval * (0.4f + 1.2f * static_cast<float>(m_seed >> 8) / 16777216.f);
            }
        }
        if (shut > 0.f)
        {
            for (const ExpressionBlinkTarget& target : m_life.blink)
            {
                const int index = findParameter(target.parameter);
                if (index >= 0)
                {
                    float& value = m_values[static_cast<std::size_t>(index)];
                    value += (target.closed - value) * shut;
                }
            }
        }
    }
    if (!m_life.breathParameter.empty())
    {
        m_breathTime = std::fmod(m_breathTime + dt, m_life.breathPeriod);
        add(m_life.breathParameter, m_life.breathAmount * (0.5f - 0.5f * std::cos(6.2831853f * m_breathTime / m_life.breathPeriod)));
    }
    // The look goes toward where it was told, fast at first and slower as it arrives.
    const float toward = 1.f - std::exp(-m_life.gazeSpeed * dt);
    m_look[0] += (m_lookWanted[0] - m_look[0]) * toward;
    m_look[1] += (m_lookWanted[1] - m_look[1]) * toward;
    for (const ExpressionGazeTarget& target : m_life.gaze)
    {
        add(target.parameter, target.amount * m_look[target.axis == 1 ? 1 : 0]);
    }
    // The mouth: it opens fast with the voice and shuts a little slower.
    if (!m_life.lipParameter.empty())
    {
        const float wanted = std::clamp((m_voiceLevel - m_life.lipFloor) * m_life.lipGain, 0.f, 1.f);
        const float seconds = wanted > m_mouth ? m_life.lipAttack : m_life.lipRelease;
        m_mouth += (wanted - m_mouth) * (seconds > 1.0e-4f ? 1.f - std::exp(-dt / seconds) : 1.f);
        add(m_life.lipParameter, m_life.lipAmount * m_mouth);
    }
    for (std::size_t i = 0; i < m_parameters.size(); ++i)
    {
        m_values[i] = std::clamp(m_values[i], m_parameters[i].minimum, m_parameters[i].maximum);
    }

    // The springs, last: they read what the others left. In steps of a 120th of a second,
    // so they swing the same at any frame rate.
    if (m_swings.size() != m_life.springs.size())
    {
        m_swings.assign(m_life.springs.size(), {});
    }
    constexpr float kStep = 1.f / 120.f;
    m_springTime = std::min(m_springTime + dt, 0.25f);
    const int steps = static_cast<int>(m_springTime / kStep);
    m_springTime -= static_cast<float>(steps) * kStep;
    for (std::size_t s = 0; s < m_life.springs.size(); ++s)
    {
        const ExpressionSpring& spring = m_life.springs[s];
        float point = spring.move * m_sideways;
        for (const ExpressionSpringInput& input : spring.inputs)
        {
            const int index = findParameter(input.parameter);
            if (index >= 0)
            {
                point += m_values[static_cast<std::size_t>(index)] * input.weight;
            }
        }
        Swing& swing = m_swings[s];
        if (!swing.started)
        {
            swing.started = true;
            swing.place = point;
            swing.speed = 0.f;
        }
        const float omega = 6.2831853f * spring.frequency;
        for (int step = 0; step < steps; ++step)
        {
            swing.speed += (omega * omega * (point - swing.place) - 2.f * spring.damping * omega * swing.speed) * kStep;
            swing.place += swing.speed * kStep;
        }
        if (!(swing.place == swing.place))
        {
            swing.place = point;
            swing.speed = 0.f;
        }
        const int output = findParameter(spring.output);
        if (output >= 0)
        {
            float& value = m_values[static_cast<std::size_t>(output)];
            value = std::clamp(value + (swing.place - point) * spring.scale, m_parameters[static_cast<std::size_t>(output)].minimum,
                m_parameters[static_cast<std::size_t>(output)].maximum);
        }
    }
}

void ExpressionRig::update(float dt, Node& node)
{
    // Where the node is along its own right, for what swings when it moves, and the look
    // toward a point of the world.
    const Matrix4& world = node.worldMatrix();
    vector3 right{world.m[0], world.m[1], world.m[2]};
    vector3 up{world.m[4], world.m[5], world.m[6]};
    const float rightLength = right.length();
    const float upLength = up.length();
    right = rightLength > 1.0e-6f ? right * (1.f / rightLength) : vector3{1.f, 0.f, 0.f};
    up = upLength > 1.0e-6f ? up * (1.f / upLength) : vector3{0.f, 1.f, 0.f};
    const vector3 place{world.m[12], world.m[13], world.m[14]};
    m_sideways = dot(place, right);
    if (m_lookAtPoint)
    {
        const vector3 from = m_lookPoint - (place + up * m_life.gazeHeight);
        m_lookWanted[0] = std::clamp(dot(from, right) / m_life.gazeRange, -1.f, 1.f);
        m_lookWanted[1] = std::clamp(dot(from, up) / m_life.gazeRange, -1.f, 1.f);
    }
    if (!m_life.lipParameter.empty() && !m_voiceHeld)
    {
        const Sound* sound = m_life.lipSound.empty() ? firstSound(node) : soundAt(node, m_life.lipSound);
        m_voiceLevel = sound ? sound->level() : 0.f;
    }
    advance(dt);
    // The meshes follow. A shape with no parameter gets one here, at its rest: it is
    // drawn from the next update on.
    m_meshes = 0;
    m_deformerVertices.assign(m_deformers.size(), 0);
    for (Soft& soft : m_soft)
    {
        soft.met = false;
    }
    m_softNext = 0;
    apply(node);
    m_soft.erase(std::remove_if(m_soft.begin(), m_soft.end(), [](const Soft& soft) { return !soft.met; }), m_soft.end());
    m_softGone = false;
    m_values.resize(m_parameters.size(), 0.f);
}

void ExpressionRig::setDeformers(std::vector<ExpressionDeformer> deformers)
{
    const bool had = !m_deformers.empty();
    const auto real = [](float value) { return std::isfinite(value) ? value : 0.f; };
    m_deformers.clear();
    for (ExpressionDeformer& deformer : deformers)
    {
        if (deformer.parameter.empty() || !(deformer.radius > 0.f) || !std::isfinite(deformer.radius))
        {
            continue;
        }
        deformer.center = {real(deformer.center.x), real(deformer.center.y), real(deformer.center.z)};
        deformer.shift = {real(deformer.shift.x), real(deformer.shift.y), real(deformer.shift.z)};
        deformer.push = real(deformer.push);
        if (findParameter(deformer.parameter) < 0)
        {
            addParameter(deformer.parameter, 0.f, 1.f, 0.f);
        }
        m_deformers.push_back(std::move(deformer));
    }
    ++m_deformerVersion;
    m_softGone = m_softGone || (had && m_deformers.empty());
    m_deformerVertices.assign(m_deformers.size(), 0);
}

bool ExpressionRig::setDeformersJson(const std::string& text, std::string& error)
{
    const nlohmann::json json = nlohmann::json::parse(text, nullptr, false);
    if (json.is_discarded() || !json.is_array())
    {
        error = "deformers must be an array";
        return false;
    }
    const auto triple = [](const nlohmann::json& from, vector3& out) {
        if (!from.is_array() || from.size() != 3 || !from[0].is_number() || !from[1].is_number() || !from[2].is_number())
        {
            return false;
        }
        out = {from[0].get<float>(), from[1].get<float>(), from[2].get<float>()};
        return true;
    };
    std::vector<ExpressionDeformer> deformers;
    for (const nlohmann::json& entry : json)
    {
        if (!entry.is_object() || !entry.contains("parameter") || !entry["parameter"].is_string() ||
            entry["parameter"].get<std::string>().empty())
        {
            error = "each deformer needs a parameter";
            return false;
        }
        ExpressionDeformer deformer;
        deformer.parameter = entry["parameter"].get<std::string>();
        if (const auto mesh = entry.find("mesh"); mesh != entry.end())
        {
            if (!mesh->is_string())
            {
                error = "mesh must be the name of a node";
                return false;
            }
            deformer.mesh = mesh->get<std::string>();
        }
        if (!entry.contains("center") || !triple(entry["center"], deformer.center))
        {
            error = "each deformer needs a center of three numbers";
            return false;
        }
        if (!entry.contains("radius") || !entry["radius"].is_number() || !(entry["radius"].get<float>() > 0.f))
        {
            error = "each deformer needs a radius over 0";
            return false;
        }
        deformer.radius = entry["radius"].get<float>();
        if (const auto push = entry.find("push"); push != entry.end())
        {
            if (!push->is_number())
            {
                error = "push must be a number";
                return false;
            }
            deformer.push = push->get<float>();
        }
        if (const auto shift = entry.find("shift"); shift != entry.end())
        {
            if (!triple(*shift, deformer.shift))
            {
                error = "shift must be three numbers";
                return false;
            }
        }
        deformers.push_back(std::move(deformer));
    }
    setDeformers(std::move(deformers));
    return true;
}

std::string ExpressionRig::deformersJson() const
{
    nlohmann::json json = nlohmann::json::array();
    for (const ExpressionDeformer& deformer : m_deformers)
    {
        json.push_back({{"parameter", deformer.parameter},
                        {"mesh", deformer.mesh},
                        {"center", {deformer.center.x, deformer.center.y, deformer.center.z}},
                        {"radius", deformer.radius},
                        {"push", deformer.push},
                        {"shift", {deformer.shift.x, deformer.shift.y, deformer.shift.z}}});
    }
    return json.dump();
}

int ExpressionRig::deformerVertices(int index) const
{
    return index >= 0 && index < static_cast<int>(m_deformerVertices.size()) ? m_deformerVertices[static_cast<std::size_t>(index)] : 0;
}

void ExpressionRig::advance(float dt)
{
    // The expressions come on and go off.
    const float step = std::max(dt, 0.f);
    for (Active& active : m_active)
    {
        const float change = active.speed * step;
        if (active.weight < active.target)
        {
            active.weight = std::min(active.target, active.weight + change);
        }
        else
        {
            active.weight = std::max(active.target, active.weight - change);
        }
    }
    m_active.erase(
        std::remove_if(m_active.begin(), m_active.end(), [](const Active& active) { return active.weight <= 0.f && active.target <= 0.f; }),
        m_active.end());

    m_values.resize(m_parameters.size());
    for (std::size_t i = 0; i < m_parameters.size(); ++i)
    {
        m_values[i] = m_parameters[i].base;
    }
    // What the clip says, over the base.
    for (const ClipValue& said : m_clip)
    {
        if (said.parameter >= 0 && said.parameter < static_cast<int>(m_values.size()))
        {
            float& value = m_values[static_cast<std::size_t>(said.parameter)];
            value += (said.value - value) * said.weight;
        }
    }
    for (const Active& active : m_active)
    {
        if (active.expression < 0 || active.expression >= static_cast<int>(m_expressions.size()))
        {
            continue;
        }
        for (const ExpressionEntry& entry : m_expressions[static_cast<std::size_t>(active.expression)].entries)
        {
            const int index = findParameter(entry.parameter);
            if (index < 0)
            {
                continue;
            }
            float& value = m_values[static_cast<std::size_t>(index)];
            switch (entry.mode)
            {
            case ExpressionMode::Add:
                value += entry.value * active.weight;
                break;
            case ExpressionMode::Multiply:
                value *= 1.f + (entry.value - 1.f) * active.weight;
                break;
            default:
                value += (entry.value - value) * active.weight;
                break;
            }
        }
    }
    for (std::size_t i = 0; i < m_parameters.size(); ++i)
    {
        m_values[i] = std::clamp(m_values[i], m_parameters[i].minimum, m_parameters[i].maximum);
    }
    live(step);
}

} // namespace mh
