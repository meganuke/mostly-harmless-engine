#include "MostlyHarmless/TailAnimator.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Camera.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SoftBody.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mh
{

const char* tailColliderShapeName(TailColliderShape shape)
{
    switch (shape)
    {
    case TailColliderShape::Sphere:
        return "sphere";
    case TailColliderShape::Capsule:
        return "capsule";
    case TailColliderShape::Box:
        return "box";
    case TailColliderShape::Plane:
        return "plane";
    }
    return "sphere";
}

bool tailColliderShapeFromName(const std::string& name, TailColliderShape& shape)
{
    for (const TailColliderShape each :
         {TailColliderShape::Sphere, TailColliderShape::Capsule, TailColliderShape::Box, TailColliderShape::Plane})
    {
        if (name == tailColliderShapeName(each))
        {
            shape = each;
            return true;
        }
    }
    return false;
}

const char* tailSmoothingName(TailSmoothing smoothing)
{
    switch (smoothing)
    {
    case TailSmoothing::Quick:
        return "quick";
    case TailSmoothing::Accelerating:
        return "accelerating";
    case TailSmoothing::Linear:
        return "linear";
    }
    return "accelerating";
}

bool tailSmoothingFromName(const std::string& name, TailSmoothing& smoothing)
{
    for (const TailSmoothing each : {TailSmoothing::Quick, TailSmoothing::Accelerating, TailSmoothing::Linear})
    {
        if (name == tailSmoothingName(each))
        {
            smoothing = each;
            return true;
        }
    }
    return false;
}

const char* tailWaveName(TailWave wave)
{
    return wave == TailWave::Sine ? "sine" : "noise";
}

bool tailWaveFromName(const std::string& name, TailWave& wave)
{
    if (name == "sine")
    {
        wave = TailWave::Sine;
        return true;
    }
    if (name == "noise")
    {
        wave = TailWave::Noise;
        return true;
    }
    return false;
}

namespace
{

constexpr int kMaxTicks = 4;
// A character that moves further than this between two updates has jumped (a respawn): the
// points go with it instead of being dragged across.
constexpr float kJump = 1.f;
// The share of the way a soft correction goes in a tick.
constexpr float kSoft = 0.02f;
// Gravity and wind are set in numbers near 1; this brings them to what a point is moved by.
constexpr float kForce = 1.f / 40.f;
constexpr float kPi = 3.14159265358979f;
constexpr float kDegrees = 180.f / kPi;
constexpr float kTiny = 1.0e-9f;

float clampTo(float value, float low, float high)
{
    return value < low ? low : (value > high ? high : value);
}

float clamp01(float value)
{
    return clampTo(value, 0.f, 1.f);
}

float mix(float a, float b, float t)
{
    return a + (b - a) * t;
}

vector3 mix(const vector3& a, const vector3& b, float t)
{
    return a + (b - a) * t;
}

bool isZero(const vector3& v)
{
    return v.x == 0.f && v.y == 0.f && v.z == 0.f;
}

vector3 scaled(const vector3& v, const vector3& by)
{
    return {v.x * by.x, v.y * by.y, v.z * by.z};
}

vector3 unscaled(const vector3& v, const vector3& by)
{
    const auto part = [](float value, float scale) { return std::fabs(scale) > 1.0e-8f ? value / scale : 0.f; };
    return {part(v.x, by.x), part(v.y, by.y), part(v.z, by.z)};
}

vector3 originOf(const Matrix4& world)
{
    return {world.m[12], world.m[13], world.m[14]};
}

vector3 transformPoint(const Matrix4& m, const vector3& p)
{
    return {
        m.m[0] * p.x + m.m[4] * p.y + m.m[8] * p.z + m.m[12],
        m.m[1] * p.x + m.m[5] * p.y + m.m[9] * p.z + m.m[13],
        m.m[2] * p.x + m.m[6] * p.y + m.m[10] * p.z + m.m[14]};
}

// How long each axis of a node is in the world.
vector3 worldScaleOf(const Matrix4& world)
{
    return {
        vector3{world.m[0], world.m[1], world.m[2]}.length(),
        vector3{world.m[4], world.m[5], world.m[6]}.length(),
        vector3{world.m[8], world.m[9], world.m[10]}.length()};
}

// How a node is turned in the world, without its scale.
quaternion worldRotation(const Node& node)
{
    Matrix4 frame = softBodyFrame(node.worldMatrix());
    frame.m[12] = 0.f;
    frame.m[13] = 0.f;
    frame.m[14] = 0.f;
    return quaternion::fromMatrix(frame).normalized();
}

float quatDot(const quaternion& a, const quaternion& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
}

bool sameRotation(const quaternion& a, const quaternion& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

bool samePosition(const vector3& a, const vector3& b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

// The shortest turn that takes the direction from to the direction to. Both of length one.
quaternion turnFromTo(const vector3& from, const vector3& to)
{
    const float cosine = dot(from, to);
    if (cosine < -0.9999f)
    {
        // Opposite: half a turn about any axis across from.
        vector3 axis = cross(from, std::fabs(from.x) < 0.9f ? vector3{1.f, 0.f, 0.f} : vector3{0.f, 1.f, 0.f});
        axis = axis.normalized();
        return quaternion{axis.x, axis.y, axis.z, 0.f};
    }
    const vector3 axis = cross(from, to);
    return quaternion{axis.x, axis.y, axis.z, 1.f + cosine}.normalized();
}

// The same for two vectors of any length; no turn when one of them has none.
quaternion turnBetween(const vector3& from, const vector3& to)
{
    const float a = from.length();
    const float b = to.length();
    if (a < kTiny || b < kTiny)
    {
        return quaternion::identity();
    }
    return turnFromTo(from / a, to / b);
}

// From a to b the short way round; t may leave 0..1.
quaternion blend(const quaternion& a, const quaternion& b, float t)
{
    const float sign = quatDot(a, b) < 0.f ? -1.f : 1.f;
    const float keep = 1.f - t;
    const quaternion mixed{
        a.x * keep + b.x * sign * t, a.y * keep + b.y * sign * t, a.z * keep + b.z * sign * t, a.w * keep + b.w * sign * t};
    const float size = quatDot(mixed, mixed);
    return size > kTiny ? mixed.normalized() : a;
}

// The angle between two rotations, in degrees.
float angleBetween(const quaternion& a, const quaternion& b)
{
    const float cosine = std::min(std::fabs(quatDot(a, b)), 1.f);
    return 2.f * std::acos(cosine) * kDegrees;
}

// From a toward b at an even pace, t of the way.
quaternion arc(const quaternion& a, const quaternion& b, float t)
{
    float cosine = quatDot(a, b);
    const float sign = cosine < 0.f ? -1.f : 1.f;
    cosine = std::min(cosine * sign, 1.f);
    if (cosine > 0.9995f)
    {
        return blend(a, b, t);
    }
    const float angle = std::acos(cosine);
    const float sine = std::sin(angle);
    const float keep = std::sin((1.f - t) * angle) / sine;
    const float take = std::sin(t * angle) / sine * sign;
    return quaternion{a.x * keep + b.x * take, a.y * keep + b.y * take, a.z * keep + b.z * take, a.w * keep + b.w * take}
        .normalized();
}

// From a toward b, by no more than so many degrees.
quaternion turnToward(const quaternion& a, const quaternion& b, float degrees)
{
    const float angle = angleBetween(a, b);
    if (angle <= degrees || angle < 1.0e-4f)
    {
        return b;
    }
    return arc(a, b, degrees / angle);
}

// A value that goes to its target like a spring that never passes it: it gathers speed and
// slows down on arriving, in about `time` seconds.
float ease(float current, float target, float& velocity, float time, float dt)
{
    time = std::max(time, 1.0e-4f);
    const float omega = 2.f / time;
    const float x = omega * dt;
    const float decay = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
    const float away = current - target;
    const float step = (velocity + omega * away) * dt;
    velocity = (velocity - omega * step) * decay;
    float out = target + (away + step) * decay;
    if ((target - current > 0.f) == (out > target))
    {
        out = target;
        velocity = 0.f;
    }
    return out;
}

vector3 ease(const vector3& current, const vector3& target, vector3& velocity, float time, float dt)
{
    time = std::max(time, 1.0e-4f);
    const float omega = 2.f / time;
    const float x = omega * dt;
    const float decay = 1.f / (1.f + x + 0.48f * x * x + 0.235f * x * x * x);
    const vector3 away = current - target;
    const vector3 step = (velocity + away * omega) * dt;
    velocity = (velocity - step * omega) * decay;
    vector3 out = target + (away + step) * decay;
    if (dot(target - current, out - target) > 0.f)
    {
        out = target;
        velocity = {};
    }
    return out;
}

// The same for a rotation. velocity holds the speed of the four numbers.
quaternion ease(const quaternion& current, quaternion target, quaternion& velocity, float time, float dt)
{
    if (quatDot(current, target) < 0.f)
    {
        target = {-target.x, -target.y, -target.z, -target.w};
    }
    quaternion out{
        ease(current.x, target.x, velocity.x, time, dt),
        ease(current.y, target.y, velocity.y, time, dt),
        ease(current.z, target.z, velocity.z, time, dt),
        ease(current.w, target.w, velocity.w, time, dt)};
    const float size = std::sqrt(quatDot(out, out));
    if (size < 1.0e-6f)
    {
        velocity = {0.f, 0.f, 0.f, 0.f};
        return target;
    }
    out = {out.x / size, out.y / size, out.z / size, out.w / size};
    // The speed along the rotation itself only changes its length, which is put back to one.
    const float along = quatDot(velocity, out);
    velocity = {velocity.x - out.x * along, velocity.y - out.y * along, velocity.z - out.z * along, velocity.w - out.w * along};
    return out;
}

std::uint32_t lattice(int x, int y)
{
    std::uint32_t h = static_cast<std::uint32_t>(x) * 0x8da6b343u ^ static_cast<std::uint32_t>(y) * 0xd8163841u;
    h ^= h >> 13;
    h *= 0x85ebca6bu;
    h ^= h >> 16;
    return h;
}

float corner(int x, int y, float dx, float dy)
{
    static const float kWays[8][2] = {{1.f, 0.f},       {-1.f, 0.f},       {0.f, 1.f},         {0.f, -1.f},
                                      {0.7071f, 0.7071f}, {-0.7071f, 0.7071f}, {0.7071f, -0.7071f}, {-0.7071f, -0.7071f}};
    const float* way = kWays[lattice(x, y) & 7u];
    return way[0] * dx + way[1] * dy;
}

// Smooth noise over a plane: about -1 to 1, and 0 at whole numbers.
float noise2(float x, float y)
{
    const float fx = std::floor(x);
    const float fy = std::floor(y);
    const int ix = static_cast<int>(fx);
    const int iy = static_cast<int>(fy);
    const float dx = x - fx;
    const float dy = y - fy;
    const auto curve = [](float t) { return t * t * t * (t * (t * 6.f - 15.f) + 10.f); };
    const float u = curve(dx);
    const float v = curve(dy);
    const float low = mix(corner(ix, iy, dx, dy), corner(ix + 1, iy, dx - 1.f, dy), u);
    const float high = mix(corner(ix, iy + 1, dx, dy - 1.f), corner(ix + 1, iy + 1, dx - 1.f, dy - 1.f), u);
    return mix(low, high, v) * 1.4142f;
}

// 0..1 from a name: where a chain's wave starts.
float nameShare(const std::string& name, std::uint32_t salt)
{
    std::uint32_t h = 2166136261u ^ salt;
    for (const char c : name)
    {
        h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    }
    h ^= h >> 15;
    h *= 0x2c1b3c6du;
    h ^= h >> 12;
    return static_cast<float>(h & 0xffffffu) / static_cast<float>(0x1000000u);
}

Animator* animatorOn(Node& node)
{
    for (const auto& object : node.objects())
    {
        if (object && object->asAnimator())
        {
            return object->asAnimator();
        }
    }
    return nullptr;
}

Node* firstChild(const Node& node)
{
    for (const auto& child : node.children())
    {
        if (child)
        {
            return child.get();
        }
    }
    return nullptr;
}

nlohmann::json number(float value)
{
    if (std::isfinite(value) && std::fabs(value - std::round(value)) < 1.0e-5f)
    {
        return static_cast<int>(std::lround(value));
    }
    return value;
}

bool vectorOf(const nlohmann::json& value, vector3& out)
{
    if (!value.is_array() || value.size() != 3 || !value[0].is_number() || !value[1].is_number() || !value[2].is_number())
    {
        return false;
    }
    out = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

nlohmann::json vectorJson(const vector3& value)
{
    return nlohmann::json::array({number(value.x), number(value.y), number(value.z)});
}

bool curveOf(const nlohmann::json& value, AnimCurve& out)
{
    if (!value.is_array())
    {
        return false;
    }
    AnimCurve curve;
    const std::size_t count = value.size();
    for (std::size_t i = 0; i < count; ++i)
    {
        const nlohmann::json& item = value[i];
        AnimCurve::Key key;
        if (item.is_number())
        {
            key.t = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.f;
            key.v = item.get<float>();
        }
        else if (item.is_object() && item.contains("t") && item["t"].is_number() && item.contains("v") && item["v"].is_number())
        {
            key.t = item["t"].get<float>();
            key.v = item["v"].get<float>();
            if (item.contains("interp"))
            {
                if (!item["interp"].is_string() || !curveInterpFromName(item["interp"].get<std::string>(), key.interp))
                {
                    return false;
                }
            }
            if (item.contains("in") && item["in"].is_number() && item.contains("out") && item["out"].is_number())
            {
                key.inTangent = item["in"].get<float>();
                key.outTangent = item["out"].get<float>();
                key.autoTangent = false;
            }
        }
        else
        {
            return false;
        }
        curve.keys.push_back(key);
    }
    curve.sortKeys();
    out = std::move(curve);
    return true;
}

nlohmann::json curveJson(const AnimCurve& curve)
{
    nlohmann::json keys = nlohmann::json::array();
    for (const AnimCurve::Key& key : curve.keys)
    {
        nlohmann::json entry = {{"t", number(key.t)}, {"v", number(key.v)}};
        if (key.interp != CurveInterp::Linear)
        {
            entry["interp"] = curveInterpName(key.interp);
        }
        if (!key.autoTangent)
        {
            entry["in"] = number(key.inTangent);
            entry["out"] = number(key.outTangent);
        }
        keys.push_back(std::move(entry));
    }
    return keys;
}

// Takes the settings out of a scene file's object.
struct SettingsReader
{
    const nlohmann::json& json;
    std::string bad;

    const nlohmann::json* at(const char* key) const
    {
        const auto found = json.find(key);
        return found == json.end() ? nullptr : &*found;
    }
    void refuse(const char* key)
    {
        if (bad.empty())
        {
            bad = key;
        }
    }
    void value(const char* key, float& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            found->is_number() ? void(out = found->get<float>()) : refuse(key);
        }
    }
    void value(const char* key, int& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            found->is_number() ? void(out = static_cast<int>(std::lround(found->get<double>()))) : refuse(key);
        }
    }
    void value(const char* key, bool& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            found->is_boolean() ? void(out = found->get<bool>()) : refuse(key);
        }
    }
    void value(const char* key, vector3& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!vectorOf(*found, out))
            {
                refuse(key);
            }
        }
    }
    void value(const char* key, std::string& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            found->is_string() ? void(out = found->get<std::string>()) : refuse(key);
        }
    }
    void value(const char* key, AnimCurve& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!curveOf(*found, out))
            {
                refuse(key);
            }
        }
    }
    void value(const char* key, TailSmoothing& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!found->is_string() || !tailSmoothingFromName(found->get<std::string>(), out))
            {
                refuse(key);
            }
        }
    }
    void value(const char* key, TailWave& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!found->is_string() || !tailWaveFromName(found->get<std::string>(), out))
            {
                refuse(key);
            }
        }
    }
};

// Puts them into one.
struct SettingsWriter
{
    nlohmann::json json = nlohmann::json::object();

    void value(const char* key, float& in) { json[key] = number(in); }
    void value(const char* key, int& in) { json[key] = in; }
    void value(const char* key, bool& in) { json[key] = in; }
    void value(const char* key, vector3& in) { json[key] = vectorJson(in); }
    void value(const char* key, std::string& in)
    {
        if (!in.empty())
        {
            json[key] = in;
        }
    }
    void value(const char* key, AnimCurve& in)
    {
        if (!in.keys.empty())
        {
            json[key] = curveJson(in);
        }
    }
    void value(const char* key, TailSmoothing& in) { json[key] = tailSmoothingName(in); }
    void value(const char* key, TailWave& in) { json[key] = tailWaveName(in); }
};

// Every setting with the key a scene file has it under.
template <typename Visitor>
void eachSetting(TailAnimatorSettings& s, Visitor& visit)
{
    visit.value("slithery", s.slithery);
    visit.value("slitheryCurve", s.slitheryCurve);
    visit.value("curling", s.curling);
    visit.value("curlingCurve", s.curlingCurve);
    visit.value("springiness", s.springiness);
    visit.value("springinessCurve", s.springinessCurve);
    visit.value("reactionSpeed", s.reactionSpeed);
    visit.value("reactionSpeedCurve", s.reactionSpeedCurve);
    visit.value("rotationRelevancy", s.rotationRelevancy);
    visit.value("rotationRelevancyCurve", s.rotationRelevancyCurve);
    visit.value("smoothing", s.smoothing);
    visit.value("sustain", s.sustain);
    visit.value("unifyBendiness", s.unifyBendiness);
    visit.value("weight", s.weight);
    visit.value("weightCurve", s.weightCurve);
    visit.value("maxStretching", s.maxStretching);
    visit.value("angleLimit", s.angleLimit);
    visit.value("angleLimitAxis", s.angleLimitAxis);
    visit.value("limitSmoothing", s.limitSmoothing);
    visit.value("motionInfluence", s.motionInfluence);
    visit.value("motionInfluenceY", s.motionInfluenceY);
    visit.value("axis2D", s.axis2D);
    visit.value("rotationOffset", s.rotationOffset);
    visit.value("curving", s.curving);
    visit.value("curvingCurve", s.curvingCurve);
    visit.value("gravity", s.gravity);
    visit.value("gravityCurve", s.gravityCurve);
    visit.value("lengthMultiplier", s.lengthMultiplier);
    visit.value("lengthCurve", s.lengthCurve);
    visit.value("endOffset", s.endOffset);
    visit.value("waving", s.waving);
    visit.value("wave", s.wave);
    visit.value("wavingSpeed", s.wavingSpeed);
    visit.value("wavingRange", s.wavingRange);
    visit.value("wavingAxis", s.wavingAxis);
    visit.value("wavingCosine", s.wavingCosine);
    visit.value("wavingCycle", s.wavingCycle);
    visit.value("wavingAlternate", s.wavingAlternate);
    visit.value("wind", s.wind);
    visit.value("windGusts", s.windGusts);
    visit.value("windTurbulence", s.windTurbulence);
    visit.value("windSpeed", s.windSpeed);
    visit.value("radius", s.radius);
    visit.value("radiusCurve", s.radiusCurve);
    visit.value("slippery", s.slippery);
    visit.value("reflect", s.reflect);
    visit.value("deflection", s.deflection);
    visit.value("deflectionAngle", s.deflectionAngle);
    visit.value("deflectionSmooth", s.deflectionSmooth);
    visit.value("deflectionFalloff", s.deflectionFalloff);
    visit.value("deflectOnlyCollisions", s.deflectOnlyCollisions);
    visit.value("ik", s.ik);
    visit.value("ikTarget", s.ikTarget);
    visit.value("ikBlend", s.ikBlend);
    visit.value("ikIterations", s.ikIterations);
    visit.value("ikWeight", s.ikWeight);
    visit.value("ikAngleLimit", s.ikAngleLimit);
    visit.value("updateRate", s.updateRate);
    visit.value("prewarm", s.prewarm);
    visit.value("maxDistance", s.maxDistance);
    visit.value("fadeTime", s.fadeTime);
}

} // namespace

std::string readTailAnimatorSettings(const nlohmann::json& json, TailAnimatorSettings& settings)
{
    if (!json.is_object())
    {
        return "settings";
    }
    SettingsReader reader{json, {}};
    eachSetting(settings, reader);
    return reader.bad;
}

nlohmann::json writeTailAnimatorSettings(const TailAnimatorSettings& settings)
{
    TailAnimatorSettings copy = settings;
    SettingsWriter writer;
    eachSetting(copy, writer);
    return writer.json;
}

bool readTailChains(const nlohmann::json& list, std::vector<TailChain>& out)
{
    if (!list.is_array())
    {
        return false;
    }
    bool whole = true;
    for (const auto& item : list)
    {
        TailChain chain;
        if (item.is_string())
        {
            chain.start = item.get<std::string>();
        }
        else if (item.is_object() && item.contains("start") && item["start"].is_string() &&
                 (!item.contains("end") || item["end"].is_string()))
        {
            chain.start = item["start"].get<std::string>();
            chain.end = item.value("end", std::string());
        }
        if (chain.start.empty())
        {
            whole = false;
            continue;
        }
        out.push_back(std::move(chain));
    }
    return whole;
}

nlohmann::json writeTailChains(const std::vector<TailChain>& chains)
{
    nlohmann::json list = nlohmann::json::array();
    for (const TailChain& chain : chains)
    {
        if (chain.end.empty())
        {
            list.push_back(chain.start);
        }
        else
        {
            list.push_back({{"start", chain.start}, {"end", chain.end}});
        }
    }
    return list;
}

bool readTailColliders(const nlohmann::json& list, std::vector<TailCollider>& out)
{
    if (!list.is_array())
    {
        return false;
    }
    bool whole = true;
    for (const auto& item : list)
    {
        TailCollider collider;
        bool good = item.is_object() && item.contains("node") && item["node"].is_string() &&
                    !item["node"].get<std::string>().empty();
        if (good)
        {
            collider.node = item["node"].get<std::string>();
            if (item.contains("shape"))
            {
                good = item["shape"].is_string() && tailColliderShapeFromName(item["shape"].get<std::string>(), collider.shape);
            }
            good = good && (!item.contains("offset") || vectorOf(item["offset"], collider.offset));
            good = good && (!item.contains("halfSize") || vectorOf(item["halfSize"], collider.halfSize));
            good = good && (!item.contains("radius") || item["radius"].is_number());
            good = good && (!item.contains("height") || item["height"].is_number());
        }
        if (!good)
        {
            whole = false;
            continue;
        }
        collider.radius = item.value("radius", collider.radius);
        collider.height = item.value("height", collider.height);
        out.push_back(std::move(collider));
    }
    return whole;
}

nlohmann::json writeTailColliders(const std::vector<TailCollider>& colliders)
{
    nlohmann::json list = nlohmann::json::array();
    for (const TailCollider& collider : colliders)
    {
        nlohmann::json item = {
            {"node", collider.node}, {"shape", tailColliderShapeName(collider.shape)}, {"offset", vectorJson(collider.offset)}};
        if (collider.shape == TailColliderShape::Sphere || collider.shape == TailColliderShape::Capsule)
        {
            item["radius"] = number(collider.radius);
        }
        if (collider.shape == TailColliderShape::Capsule)
        {
            item["height"] = number(collider.height);
        }
        if (collider.shape == TailColliderShape::Box)
        {
            item["halfSize"] = vectorJson(collider.halfSize);
        }
        list.push_back(std::move(item));
    }
    return list;
}

struct TailAnimator::Impl
{
    // What a point is given, read from the settings and their curves once.
    struct Values
    {
        float slithery = 1.f;
        // The share of the way to where it is pulled a point goes in a tick.
        float pull = 0.5f;
        // The share of its speed it keeps.
        float keep = 0.1f;
        float reaction = 1.f;
        float rotation = 1.f;
        float weight = 1.f;
        float length = 1.f;
        float radius = 0.f;
        vector3 gravity{};
        bool curls = false;
        // The curl a bone that follows the one before takes, and the one a bone that holds to
        // the animation takes, which has to add up along the chain by itself.
        quaternion curl;
        quaternion stiffCurl;
    };

    struct Bone
    {
        Node* node = nullptr;
        // What the animation gave it, and what this object last wrote over it.
        quaternion animated;
        vector3 animatedPosition{};
        quaternion written;
        vector3 writtenPosition{};
        bool hasWritten = false;
        // This frame, before the motion: the animation's, with the first bone's swing and
        // the reach.
        quaternion local;
        quaternion world;
        vector3 scale{1.f, 1.f, 1.f};
    };

    // What a chain's motion is made of: a point for each bone's origin and one for the tip,
    // and the turn each bone was last given.
    struct State
    {
        std::vector<vector3> position;
        std::vector<vector3> previous;
        std::vector<vector3> velocity;
        std::vector<vector3> push;
        std::vector<float> contactTime;
        std::vector<char> contact;
        std::vector<quaternion> reference;
        std::vector<quaternion> referenceBefore;
        std::vector<quaternion> turning;

        void start(const std::vector<vector3>& rest, const std::vector<Bone>& bones)
        {
            position = rest;
            previous = rest;
            velocity.assign(rest.size(), vector3{});
            push.assign(rest.size(), vector3{});
            contactTime.assign(rest.size(), 0.f);
            contact.assign(rest.size(), 0);
            reference.resize(bones.size());
            for (std::size_t i = 0; i < bones.size(); ++i)
            {
                reference[i] = bones[i].world;
            }
            referenceBefore = reference;
            turning.assign(bones.size(), quaternion{0.f, 0.f, 0.f, 0.f});
        }

        void shift(const vector3& by)
        {
            for (std::size_t i = 0; i < position.size(); ++i)
            {
                position[i] += by;
                previous[i] += by;
            }
        }
    };

    struct Chain
    {
        std::string start;
        std::vector<Bone> bones;
        // By point: as many as bones, and the tip.
        std::vector<Values> values;
        // Where the last bone ends, in its own space, and whether the settings said so.
        vector3 tipLocal{};
        bool tipSet = false;
        // The wavingCycle its wave was started with.
        float cycle = 0.f;
        // How long each bone is at rest in the world ([j] from point j-1 to j), and all of them.
        std::vector<float> restLength;
        float length = 0.f;

        State live;
        // Deflection only: the same chain run with no deflection, which is where a bend is
        // looked for, so what deflection does is not taken for a bend.
        State plain;
        bool plainStarted = false;
        std::vector<float> bend;
        std::vector<float> bendSmooth;
        std::vector<float> bendSpeed;
        std::vector<int> bendHold;
        std::vector<vector3> bendAt;

        bool started = false;
        // Where each point is from the first bone, at the last tick and at the one before.
        std::vector<vector3> offsetNow;
        std::vector<vector3> offsetBefore;
        // The first bone's place this frame, the frame before, and at the last tick.
        vector3 anchor{};
        vector3 anchorBefore{};
        vector3 anchorTick{};

        // This frame, before the motion.
        quaternion parentWorld;
        // Where the animation puts each point.
        std::vector<vector3> rest;
        // [j]: from point j-1 to point j along bone j-1's axes, in metres.
        std::vector<vector3> span;
        // Where each point is shown.
        std::vector<vector3> shown;
        vector3 wind{};

        float waveTime = 0.f;
        float waveCosTime = 0.f;
        float windPhase = 0.f;
    };

    struct Shape
    {
        Node* node = nullptr;
        TailColliderShape shape = TailColliderShape::Sphere;
        vector3 offset{};
        float radius = 0.f;
        float height = 0.f;
        vector3 halfSize{};
        // This frame.
        vector3 centre{};
        vector3 axisX{1.f, 0.f, 0.f};
        vector3 axisY{0.f, 1.f, 0.f};
        vector3 axisZ{0.f, 0.f, 1.f};
    };

    TailAnimatorSettings settings;
    std::vector<TailChain> chainEntries;
    std::vector<TailCollider> colliderEntries;

    bool bound = false;
    const void* boundScene = nullptr;
    std::uint64_t boundVersion = ~0ull;
    Animator* animator = nullptr;
    std::vector<Chain> chains;
    std::vector<Shape> shapes;
    Node* reachNode = nullptr;
    bool hasReachPoint = false;
    vector3 reachPoint{};
    bool valuesStale = true;
    // No weight, or too far: the bones are the animation's.
    bool idle = false;
    float clock = 0.f;
    float tick = 1.f / 60.f;
    float windTime = 0.f;
    float fade = 1.f;
    bool handed = false;
    std::vector<BonePose> poses;

    void release(const TailAnimator* owner);
    void bind(TailAnimator& owner);
    bool addChain(Node& character, const TailChain& entry, std::size_t index);
    void readValues(Chain& chain) const;
    void placeShapes();
    void capture(Chain& chain) const;
    void restore(Chain& chain) const;
    void forward(Chain& chain) const;
    void reach(Chain& chain) const;
    void begin(Chain& chain, float dt);
    void run(Chain& chain, const vector3& anchor);
    void step(Chain& chain, State& state, const vector3& anchor, const vector3& carried, const vector3& kick, bool deflect) const;
    void findBends(Chain& chain) const;
    void limitStretch(const Chain& chain, State& state, int j, float length) const;
    void limitAngle(const Chain& chain, State& state, int j) const;
    bool pushOut(vector3& point, float radius) const;
    vector3 smoothPoint(const vector3& from, const vector3& to, vector3& velocity, float speed) const;
    quaternion smoothTurn(const quaternion& from, const quaternion& to, quaternion& velocity, float speed) const;
    void write(Chain& chain, float between, float total);
};

void TailAnimator::Impl::release(const TailAnimator* owner)
{
    // The Animator may already be gone with its node: it is not reached through the pointer
    // kept, and the list it was given is taken away by this object's address.
    if (handed)
    {
        Animator::dropBonePoses(owner);
        handed = false;
    }
    chains.clear();
    shapes.clear();
    animator = nullptr;
    reachNode = nullptr;
    bound = false;
}

bool TailAnimator::Impl::addChain(Node& character, const TailChain& entry, std::size_t index)
{
    Node* first = entry.start.empty() ? nullptr : character.find(entry.start);
    if (!first)
    {
        return false;
    }
    std::vector<Node*> nodes;
    if (entry.end.empty() || entry.end == entry.start)
    {
        if (entry.end.empty())
        {
            for (Node* each = first; each; each = firstChild(*each))
            {
                nodes.push_back(each);
            }
        }
        else
        {
            nodes.push_back(first);
        }
    }
    else
    {
        Node* last = first->find(entry.end);
        for (Node* each = last; each; each = each->parent())
        {
            nodes.push_back(each);
            if (each == first)
            {
                break;
            }
        }
        if (nodes.empty() || nodes.back() != first)
        {
            // The end is not under the start.
            return false;
        }
        std::reverse(nodes.begin(), nodes.end());
    }

    Chain chain;
    chain.start = entry.start;
    for (Node* each : nodes)
    {
        Bone bone;
        bone.node = each;
        bone.animated = each->rotation();
        bone.animatedPosition = each->position();
        chain.bones.push_back(bone);
    }
    const std::size_t count = chain.bones.size();
    Node& last = *nodes.back();
    if (!isZero(settings.endOffset))
    {
        chain.tipLocal = settings.endOffset;
        chain.tipSet = true;
    }
    else if (const Node* beyond = firstChild(last))
    {
        chain.tipLocal = beyond->position();
    }
    else if (const Node* above = last.parent())
    {
        // As far as the bone before is long, the way that one points.
        const vector3 along = originOf(last.worldMatrix()) - originOf(above->worldMatrix());
        chain.tipLocal = unscaled(worldRotation(last).conjugated().rotate(along), worldScaleOf(last.worldMatrix()));
    }
    if (chain.tipLocal.lengthSquared() < 1.0e-12f)
    {
        chain.tipLocal = {0.f, 0.05f, 0.f};
    }
    chain.restLength.assign(count + 1, 0.f);
    for (std::size_t j = 1; j <= count; ++j)
    {
        const vector3 scale = worldScaleOf(chain.bones[j - 1].node->worldMatrix());
        const vector3 local = j < count ? chain.bones[j].animatedPosition : chain.tipLocal;
        chain.restLength[j] = scaled(local, scale).length();
        chain.length += chain.restLength[j];
    }
    if (settings.wavingCycle == 0.f)
    {
        chain.waveTime = (nameShare(entry.start, static_cast<std::uint32_t>(index)) * 2.f - 1.f) * kPi * 100.f;
        chain.waveCosTime = (nameShare(entry.start, static_cast<std::uint32_t>(index) + 977u) * 2.f - 1.f) * kPi * 50.f;
    }
    else
    {
        chain.waveTime = settings.wavingCycle;
        chain.waveCosTime = settings.wavingCycle;
    }
    chain.cycle = settings.wavingCycle;
    chain.windPhase = static_cast<float>(index) * 1.618f;
    chain.rest.assign(count + 1, vector3{});
    chain.span.assign(count + 1, vector3{});
    chain.shown.assign(count + 1, vector3{});
    chain.offsetNow.assign(count + 1, vector3{});
    chain.offsetBefore.assign(count + 1, vector3{});
    chains.push_back(std::move(chain));
    return true;
}

void TailAnimator::Impl::bind(TailAnimator& owner)
{
    // Kept as numbers to compare with: the nodes and the Animator they point at may be gone.
    const Animator* before = animator;
    std::vector<Chain> old = std::move(chains);
    chains.clear();
    shapes.clear();
    animator = nullptr;
    reachNode = nullptr;
    bound = true;
    Node* own = owner.node();
    if (!own)
    {
        if (handed)
        {
            Animator::dropBonePoses(&owner);
            handed = false;
        }
        return;
    }
    // The character: the nearest node, from this one up, that has an Animator on it or on
    // one of its children. With none, the bones are looked for under this node's parent.
    Node* character = nullptr;
    for (Node* level = own; level && !character; level = level->parent())
    {
        if (Animator* found = animatorOn(*level))
        {
            animator = found;
            character = level;
            break;
        }
        for (const auto& child : level->children())
        {
            if (child)
            {
                if (Animator* found = animatorOn(*child))
                {
                    animator = found;
                    character = level;
                    break;
                }
            }
        }
    }
    if (!character)
    {
        character = own->parent() ? own->parent() : own;
    }
    if (handed && before != animator)
    {
        Animator::dropBonePoses(&owner);
        handed = false;
    }
    for (std::size_t i = 0; i < chainEntries.size(); ++i)
    {
        if (!addChain(*character, chainEntries[i], i))
        {
            continue;
        }
        // A chain found again with the bones it had goes on as it was: the scene's tree
        // changes whenever a node comes or goes anywhere in it, and a tail must not start
        // over each time, nor take the pose it was last given for the animation's.
        Chain& fresh = chains.back();
        for (Chain& kept : old)
        {
            bool same = kept.start == fresh.start && kept.bones.size() == fresh.bones.size();
            for (std::size_t b = 0; same && b < kept.bones.size(); ++b)
            {
                same = kept.bones[b].node == fresh.bones[b].node;
            }
            if (!same)
            {
                continue;
            }
            if (fresh.tipSet || kept.tipSet)
            {
                kept.length += fresh.restLength.back() - kept.restLength.back();
                kept.restLength.back() = fresh.restLength.back();
                kept.tipLocal = fresh.tipLocal;
                kept.tipSet = fresh.tipSet;
            }
            if (kept.cycle != fresh.cycle)
            {
                kept.waveTime = fresh.waveTime;
                kept.waveCosTime = fresh.waveCosTime;
                kept.cycle = fresh.cycle;
            }
            kept.windPhase = fresh.windPhase;
            fresh = std::move(kept);
            kept.bones.clear();
            break;
        }
    }
    Scene* scene = own->scene();
    const auto find = [&](const std::string& name) -> Node* {
        if (name.empty())
        {
            return nullptr;
        }
        if (Node* found = character->find(name))
        {
            return found;
        }
        return scene ? scene->root().find(name) : nullptr;
    };
    for (const TailCollider& collider : colliderEntries)
    {
        if (Node* found = find(collider.node))
        {
            Shape shape;
            shape.node = found;
            shape.shape = collider.shape;
            shape.offset = collider.offset;
            shape.radius = std::max(collider.radius, 0.f);
            shape.height = std::max(collider.height, 0.f);
            shape.halfSize = {
                std::max(collider.halfSize.x, 0.f), std::max(collider.halfSize.y, 0.f), std::max(collider.halfSize.z, 0.f)};
            shapes.push_back(shape);
        }
    }
    reachNode = find(settings.ikTarget);
    valuesStale = true;
}

void TailAnimator::Impl::readValues(Chain& chain) const
{
    const std::size_t count = chain.bones.size();
    chain.values.assign(count + 1, Values{});
    for (std::size_t j = 0; j <= count; ++j)
    {
        const float t = static_cast<float>(j) / static_cast<float>(count);
        Values& values = chain.values[j];
        values.slithery = clampTo(settings.slithery * settings.slitheryCurve.evaluate(t), 0.f, 1.2f);
        const float curling = clamp01(settings.curling * settings.curlingCurve.evaluate(t));
        const float springiness = clamp01(settings.springiness * settings.springinessCurve.evaluate(t));
        const float follow = clamp01(values.slithery);
        // A chain that holds to the animation is pulled harder and keeps more of its speed
        // than one that follows itself, which would otherwise never settle.
        float pull = mix(mix(0.5f, 0.125f, curling), mix(0.95f, 0.135f, curling), follow);
        values.keep = mix(mix(0.65f, 0.9f, springiness), mix(0.1f, 0.85f, springiness), follow);
        if (settings.unifyBendiness > 0.f && chain.length > kTiny)
        {
            // Many short bones bend more than few long ones under the same pull: a bone that
            // is a small part of its chain is pulled harder.
            float share = std::sqrt(chain.restLength[j] / chain.length);
            share = share > 0.f ? share : 1.f;
            pull *= mix(1.f, clampTo(pull * 0.5f / share, 0.15f, 1.4f), settings.unifyBendiness);
        }
        values.pull = pull;
        values.reaction = clamp01(settings.reactionSpeed * settings.reactionSpeedCurve.evaluate(t));
        values.rotation = clamp01(settings.rotationRelevancy * settings.rotationRelevancyCurve.evaluate(t));
        values.weight = clamp01(settings.weight * settings.weightCurve.evaluate(t));
        values.length = std::max(settings.lengthMultiplier * settings.lengthCurve.evaluate(t), 0.f);
        values.radius = std::max(settings.radius * settings.radiusCurve.evaluate(t), 0.f);
        // A chain that holds to the animation does not hang by itself further down: the pull
        // grows along it instead.
        values.gravity = settings.gravity *
                         (kForce * settings.gravityCurve.evaluate(t) * (1.f + static_cast<float>(j) * 0.5f * (1.f - follow)));
        const vector3 curl = settings.curving * settings.curvingCurve.evaluate(t);
        values.curls = !isZero(curl);
        if (values.curls)
        {
            values.curl = quaternion::fromEulerYXZ(curl);
            values.stiffCurl = quaternion::fromEulerYXZ(curl * static_cast<float>(j));
        }
    }
}

void TailAnimator::Impl::placeShapes()
{
    for (Shape& shape : shapes)
    {
        const Matrix4 frame = softBodyFrame(shape.node->worldMatrix());
        shape.centre = transformPoint(frame, shape.offset);
        shape.axisX = vector3{frame.m[0], frame.m[1], frame.m[2]}.normalized();
        shape.axisY = vector3{frame.m[4], frame.m[5], frame.m[6]}.normalized();
        shape.axisZ = vector3{frame.m[8], frame.m[9], frame.m[10]}.normalized();
    }
}

// Moves a point of that radius out of every collider. True when one of them moved it.
bool TailAnimator::Impl::pushOut(vector3& point, float radius) const
{
    bool pushed = false;
    for (const Shape& shape : shapes)
    {
        switch (shape.shape)
        {
        case TailColliderShape::Sphere:
        case TailColliderShape::Capsule:
        {
            vector3 centre = shape.centre;
            if (shape.shape == TailColliderShape::Capsule)
            {
                const float half = shape.height * 0.5f;
                centre = shape.centre + shape.axisY * clampTo(dot(point - shape.centre, shape.axisY), -half, half);
            }
            const float reach = shape.radius + radius;
            const vector3 away = point - centre;
            const float distance = away.length();
            if (distance < reach)
            {
                // On the centre itself any way out will do; along a capsule's axis is not one.
                const vector3& fallback = shape.shape == TailColliderShape::Capsule ? shape.axisX : shape.axisY;
                point = centre + (distance > kTiny ? away / distance : fallback) * reach;
                pushed = true;
            }
            break;
        }
        case TailColliderShape::Box:
        {
            const vector3 from = point - shape.centre;
            const vector3 local{dot(from, shape.axisX), dot(from, shape.axisY), dot(from, shape.axisZ)};
            const vector3 nearest{
                clampTo(local.x, -shape.halfSize.x, shape.halfSize.x),
                clampTo(local.y, -shape.halfSize.y, shape.halfSize.y),
                clampTo(local.z, -shape.halfSize.z, shape.halfSize.z)};
            const vector3 out = local - nearest;
            const float distance = out.length();
            vector3 moved = local;
            if (distance > kTiny)
            {
                if (distance >= radius)
                {
                    break;
                }
                moved = nearest + out * (radius / distance);
            }
            else
            {
                // Inside: out through the nearest face.
                const float left[3] = {
                    shape.halfSize.x - std::fabs(local.x), shape.halfSize.y - std::fabs(local.y),
                    shape.halfSize.z - std::fabs(local.z)};
                const int axis = left[0] <= left[1] && left[0] <= left[2] ? 0 : (left[1] <= left[2] ? 1 : 2);
                float* part = axis == 0 ? &moved.x : (axis == 1 ? &moved.y : &moved.z);
                const float half = axis == 0 ? shape.halfSize.x : (axis == 1 ? shape.halfSize.y : shape.halfSize.z);
                *part = (*part < 0.f ? -1.f : 1.f) * (half + radius);
            }
            point = shape.centre + shape.axisX * moved.x + shape.axisY * moved.y + shape.axisZ * moved.z;
            pushed = true;
            break;
        }
        case TailColliderShape::Plane:
        {
            const float height = dot(point - shape.centre, shape.axisY);
            if (height < radius)
            {
                point += shape.axisY * (radius - height);
                pushed = true;
            }
            break;
        }
        }
    }
    return pushed;
}

vector3 TailAnimator::Impl::smoothPoint(const vector3& from, const vector3& to, vector3& velocity, float speed) const
{
    switch (settings.smoothing)
    {
    case TailSmoothing::Quick:
        return mix(from, to, speed);
    case TailSmoothing::Linear:
    {
        const vector3 way = to - from;
        const float distance = way.length();
        const float most = kSoft * speed * 45.f;
        return distance <= most || distance < kTiny ? to : from + way * (most / distance);
    }
    case TailSmoothing::Accelerating:
        break;
    }
    return ease(from, to, velocity, mix(0.08f, 0.0001f, std::sqrt(std::sqrt(speed))), tick);
}

quaternion TailAnimator::Impl::smoothTurn(const quaternion& from, const quaternion& to, quaternion& velocity, float speed) const
{
    switch (settings.smoothing)
    {
    case TailSmoothing::Quick:
        return blend(from, to, speed);
    case TailSmoothing::Linear:
        return turnToward(from, to, speed * kSoft * 1600.f);
    case TailSmoothing::Accelerating:
        break;
    }
    return ease(from, to, velocity, mix(0.25f, 0.0001f, std::sqrt(std::sqrt(speed))), tick);
}

// What the animation wants of each bone: what someone else wrote this frame, or what it had
// when nobody has written since this object did.
void TailAnimator::Impl::capture(Chain& chain) const
{
    for (Bone& bone : chain.bones)
    {
        const quaternion rotation = bone.node->rotation();
        if (!bone.hasWritten || !sameRotation(rotation, bone.written))
        {
            bone.animated = rotation;
        }
        const vector3 position = bone.node->position();
        if (!bone.hasWritten || !samePosition(position, bone.writtenPosition))
        {
            bone.animatedPosition = position;
        }
    }
    restore(chain);
}

void TailAnimator::Impl::restore(Chain& chain) const
{
    for (Bone& bone : chain.bones)
    {
        bone.node->setRotation(bone.animated);
        bone.node->setPosition(bone.animatedPosition);
    }
}

// Each bone's turn in the world and where each point is, from the bones' turns in their
// parents.
void TailAnimator::Impl::forward(Chain& chain) const
{
    const std::size_t count = chain.bones.size();
    chain.bones[0].world = (chain.parentWorld * chain.bones[0].local).normalized();
    chain.rest[0] = chain.anchor;
    for (std::size_t j = 1; j <= count; ++j)
    {
        const Bone& before = chain.bones[j - 1];
        chain.rest[j] = chain.rest[j - 1] + before.world.rotate(chain.span[j]);
        if (j < count)
        {
            chain.bones[j].world = (before.world * chain.bones[j].local).normalized();
        }
    }
}

// Bends the chain for its tip to touch the point reached for: each bone in turn, from the
// last to the first, is turned so the tip comes toward the point, as far as it is allowed.
void TailAnimator::Impl::reach(Chain& chain) const
{
    vector3 goal;
    if (hasReachPoint)
    {
        goal = reachPoint;
    }
    else if (reachNode)
    {
        goal = originOf(reachNode->worldMatrix());
    }
    else
    {
        return;
    }
    if (settings.ikBlend <= 0.f)
    {
        return;
    }
    const std::size_t count = chain.bones.size();
    std::vector<quaternion> before(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        before[i] = chain.bones[i].local;
    }
    forward(chain);
    const float share = settings.ikWeight / (static_cast<float>(count) * 1.3f);
    for (int pass = 0; pass < settings.ikIterations; ++pass)
    {
        for (std::size_t back = 0; back < count; ++back)
        {
            const std::size_t i = count - 1 - back;
            Bone& bone = chain.bones[i];
            const float weight = settings.ikWeight - share * static_cast<float>(i);
            if (weight <= 0.f)
            {
                continue;
            }
            quaternion turn = turnBetween(chain.rest[count] - chain.rest[i], goal - chain.rest[i]);
            if (weight < 1.f)
            {
                turn = blend(quaternion::identity(), turn, weight);
            }
            const quaternion above = i == 0 ? chain.parentWorld : chain.bones[i - 1].world;
            quaternion local = (above.conjugated() * (turn * bone.world)).normalized();
            // The first bones turn least: a tail bends along its length, not at its root.
            const float limit =
                settings.ikAngleLimit * std::min(1.f, static_cast<float>(i + 1) / static_cast<float>(count) * 3.f);
            if (settings.ikAngleLimit < 180.f)
            {
                const float angle = angleBetween(before[i], local);
                if (angle > limit)
                {
                    local = arc(before[i], local, limit / std::max(angle, 1.0e-4f));
                }
            }
            bone.local = local;
            forward(chain);
        }
    }
    if (settings.ikBlend < 1.f)
    {
        for (std::size_t i = 0; i < count; ++i)
        {
            chain.bones[i].local = arc(before[i], chain.bones[i].local, settings.ikBlend);
        }
    }
}

// This frame's pose before the motion: the animation's, the first bone's swing, the reach.
void TailAnimator::Impl::begin(Chain& chain, float dt)
{
    const std::size_t count = chain.bones.size();
    capture(chain);
    const Node* above = chain.bones[0].node->parent();
    chain.parentWorld = above ? worldRotation(*above) : quaternion::identity();
    for (Bone& bone : chain.bones)
    {
        bone.local = bone.animated;
        bone.scale = worldScaleOf(bone.node->worldMatrix());
    }
    for (std::size_t j = 1; j <= count; ++j)
    {
        chain.span[j] = scaled(j < count ? chain.bones[j].animatedPosition : chain.tipLocal, chain.bones[j - 1].scale);
    }
    chain.anchor = originOf(chain.bones[0].node->worldMatrix());

    quaternion offset = quaternion::fromEulerYXZ(settings.rotationOffset);
    if (settings.waving)
    {
        const float weight = chain.values[0].weight;
        chain.waveTime += dt * 2.f * settings.wavingSpeed;
        vector3 swing;
        if (settings.wave == TailWave::Sine)
        {
            float angle = std::sin(chain.waveTime) * 30.f * settings.wavingRange;
            if (settings.wavingCosine)
            {
                chain.waveCosTime += dt * 2.535f * settings.wavingSpeed;
                angle += std::cos(chain.waveCosTime) * 27.f * settings.wavingRange;
            }
            swing = settings.wavingAxis * (angle * weight);
        }
        else
        {
            const float at = chain.waveTime * 0.23f;
            const float other = settings.wavingAlternate;
            const vector3 noise{
                noise2(at, other * -5.3f), noise2(other * 100.7f + at, at + other * 100.7f), noise2(other * 20.9f, at)};
            swing = scaled(settings.wavingAxis, noise) * (settings.wavingRange * 35.f * weight);
        }
        offset = quaternion::fromEulerYXZ(swing) * offset;
    }
    chain.bones[0].local = (chain.bones[0].animated * offset).normalized();

    if (settings.ik)
    {
        reach(chain);
    }
    forward(chain);

    chain.wind = {};
    if (!isZero(settings.wind))
    {
        const float at = windTime + chain.windPhase;
        const float strength = std::max(1.f + settings.windGusts * noise2(at * 0.6f, 3.7f), 0.f);
        chain.wind = settings.wind * strength;
        if (settings.windTurbulence > 0.f)
        {
            const vector3 gust{noise2(at * 1.3f, 17.1f), noise2(at * 1.7f, 41.3f), noise2(at * 1.1f, 73.9f)};
            chain.wind += gust * (settings.wind.length() * settings.windTurbulence);
        }
        chain.wind *= kForce;
    }
}

// Holds a bone to how far it may stretch.
void TailAnimator::Impl::limitStretch(const Chain& chain, State& state, int j, float length) const
{
    (void)chain;
    const std::size_t at = static_cast<std::size_t>(j);
    const vector3 back = state.position[at - 1] - state.position[at];
    const float distance = back.length();
    if (distance <= kTiny)
    {
        return;
    }
    const float stretch = settings.maxStretching;
    const vector3 atLength = state.position[at] + back * ((distance - length) / distance);
    const float longest = length + length * 2.5f * stretch;
    if (distance > longest)
    {
        if (stretch <= 0.f)
        {
            state.position[at] = atLength;
            return;
        }
        // The less it may stretch, the harder it is brought back.
        float share = clampTo(1.f - longest / distance + mix(0.4f, 0.f, stretch), 0.f, 0.99f);
        if (settings.reactionSpeed < 0.5f)
        {
            share *= kSoft * (10.f + settings.reactionSpeed * 30.f);
        }
        state.position[at] = mix(state.position[at], state.position[at - 1] - back * (longest / distance), share);
        return;
    }
    const float loose = length + length * 1.1f * stretch;
    if (distance < loose)
    {
        if (stretch <= 0.f)
        {
            state.position[at] = atLength;
            return;
        }
        const float share = clamp01(1.f - distance / loose + mix(0.4f, 0.f, stretch) * 1.5f);
        state.position[at] = mix(state.position[at], atLength, share);
    }
}

// Holds a bone to how far it may turn from where the animation points it. It keeps the
// length it has.
void TailAnimator::Impl::limitAngle(const Chain& chain, State& state, int j) const
{
    const std::size_t at = static_cast<std::size_t>(j);
    const Bone& bone = chain.bones[at - 1];
    const vector3 animated = bone.world.rotate(chain.span[at]);
    const vector3 now = state.position[at] - state.position[at - 1];
    const float distance = now.length();
    const float animatedLength = animated.length();
    if (distance < kTiny || animatedLength < kTiny)
    {
        return;
    }
    const vector3 from = animated / animatedLength;
    const vector3 to = now / distance;
    const float limit = settings.angleLimit;
    vector3 held;
    float over = 0.f;
    if (isZero(settings.angleLimitAxis))
    {
        const float angle = std::acos(clampTo(dot(from, to), -1.f, 1.f)) * kDegrees;
        if (angle <= limit)
        {
            return;
        }
        over = angle - limit;
        vector3 axis = cross(from, to);
        if (axis.lengthSquared() < 1.0e-12f)
        {
            axis = cross(from, std::fabs(from.x) < 0.9f ? vector3{1.f, 0.f, 0.f} : vector3{0.f, 1.f, 0.f});
        }
        held = quaternion::fromAxisAngle(axis.normalized(), limit).rotate(from);
    }
    else
    {
        // The turn from where the animation points the bone, along the bone's own axes, taken
        // apart into the turn about the axis and the rest. Only the first is held.
        const vector3 axis = settings.angleLimitAxis.normalized();
        const quaternion turn = (bone.world.conjugated() * turnFromTo(from, to) * bone.world).normalized();
        const float along = turn.x * axis.x + turn.y * axis.y + turn.z * axis.z;
        quaternion about{axis.x * along, axis.y * along, axis.z * along, turn.w};
        if (quatDot(about, about) < 1.0e-12f)
        {
            return;
        }
        about = about.normalized();
        float angle = 2.f * std::atan2(about.x * axis.x + about.y * axis.y + about.z * axis.z, about.w) * kDegrees;
        angle = angle > 180.f ? angle - 360.f : (angle < -180.f ? angle + 360.f : angle);
        const float kept = clampTo(angle, -limit, limit);
        over = std::fabs(angle - kept);
        if (over < 1.0e-4f)
        {
            return;
        }
        const quaternion rest = (turn * about.conjugated()).normalized();
        const quaternion bounded = rest * quaternion::fromAxisAngle(axis, kept);
        held = bone.world.rotate(bounded.rotate(bone.world.conjugated().rotate(from)));
    }
    vector3 way = held;
    if (settings.limitSmoothing > 0.f)
    {
        // The further past the limit, the more of the way back in one tick.
        const float share =
            clamp01(kSoft * mix(55.f, 15.f, settings.limitSmoothing) * std::min(over / std::max(limit, 1.0e-4f), 1.f));
        way = mix(to, held, share);
        const float size = way.length();
        way = size > kTiny ? way / size : held;
    }
    state.position[at] = state.position[at - 1] + way * distance;
}

// Looks for the bones a collider has bent in the chain run with no deflection.
void TailAnimator::Impl::findBends(Chain& chain) const
{
    const std::size_t count = chain.bones.size();
    const float threshold = settings.deflectionAngle / 90.f;
    const float time = settings.deflectionSmooth / 9.f;
    for (std::size_t j = 1; j < count; ++j)
    {
        const Bone& bone = chain.bones[j - 1];
        // How the bone lies now and how the animation lays it, along the axes of the bone before.
        const vector3 rest = chain.span[j];
        const vector3 now = bone.world.conjugated().rotate(chain.plain.position[j] - chain.plain.position[j - 1]);
        const vector3 apart = rest - now;
        const float restLength = rest.length();
        const float apartLength = apart.length();
        chain.bend[j] = restLength > kTiny && apartLength > kTiny ? dot(rest, apart) / (restLength * apartLength) : 0.f;
        const bool bent = chain.bend[j] >= threshold;
        if (time <= 1.0e-5f)
        {
            chain.bendSmooth[j] = bent ? 1.f : 0.f;
        }
        else
        {
            chain.bendSmooth[j] =
                ease(chain.bendSmooth[j], bent ? 1.f : 0.f, chain.bendSpeed[j], bent ? time : time / 1.5f, tick);
        }
        const bool counts = chain.bendSmooth[j] > 1.0e-4f &&
                            (!settings.deflectOnlyCollisions || chain.plain.contactTime[j] > 0.f);
        if (counts)
        {
            // Kept a few ticks after it stops counting, so it does not flicker.
            chain.bendHold[j] = 3;
            chain.bendAt[j] = chain.plain.position[std::min(j + 2, count)];
        }
        else if (chain.bendHold[j] > 0)
        {
            --chain.bendHold[j];
        }
    }
}

// One tick of one chain's points.
void TailAnimator::Impl::step(
    Chain& chain, State& state, const vector3& anchor, const vector3& carried, const vector3& kick, bool deflect) const
{
    const int count = static_cast<int>(chain.bones.size());
    // Where the animation puts the points is known for this frame's first bone; this tick's
    // may be part of the way there.
    const vector3 slide = anchor - chain.anchor;
    state.previous[0] = state.position[0];
    state.position[0] = anchor;
    state.referenceBefore[0] = state.reference[0];
    state.reference[0] = chain.bones[0].world;

    // Each point goes on the way it was going.
    for (int j = 1; j <= count; ++j)
    {
        const std::size_t at = static_cast<std::size_t>(j);
        state.position[at] += carried;
        state.previous[at] += carried;
        if (j == 1)
        {
            state.previous[at] += kick;
        }
        const vector3 push = state.position[at] - state.previous[at];
        state.previous[at] = state.position[at];
        const float keep = chain.values[at].keep * (state.contact[at] ? settings.slippery : 1.f);
        state.position[at] += push * keep;
        state.push[at] = push;
    }

    const bool collides = !shapes.empty();
    for (int j = 1; j <= count; ++j)
    {
        const std::size_t at = static_cast<std::size_t>(j);
        const std::size_t b = at - 1;
        const Values& values = chain.values[at];
        const Bone& bone = chain.bones[b];
        const vector3 span = chain.span[at] * values.length;
        const float length = span.length();

        // Where the bone before puts it: by how the animation turns that bone, or by how the
        // bone before that one was turned at the last tick, which is what sends a turn down
        // the chain a bone a tick.
        const float follow = collides && state.contactTime[at] > 0.f ? settings.reflect : values.slithery;
        quaternion turn = values.curls ? bone.world * values.stiffCurl : bone.world;
        if (follow > 0.f)
        {
            quaternion lead = b == 0 ? chain.parentWorld : state.reference[b - 1];
            if (b > 0 && values.slithery > 1.f)
            {
                lead = blend(lead, state.referenceBefore[b - 1], (values.slithery - 1.f) * 5.f);
            }
            const quaternion trailing = values.curls ? lead * values.curl * bone.local : lead * bone.local;
            turn = follow >= 1.f ? trailing.normalized() : blend(turn, trailing, follow);
        }
        vector3 target = state.position[b] + turn.rotate(span);

        // Gravity and wind turn it about the point before, so a steady push gives a steady pose.
        vector3 force = values.gravity + chain.wind;
        if (!isZero(force))
        {
            force = force / std::max(values.pull, 1.0e-4f);
            const vector3 out = target - state.position[b];
            const vector3 bent = out + force * length;
            const float size = bent.length();
            if (size > kTiny)
            {
                target = state.position[b] + bent * (out.length() / size);
            }
        }

        state.position[at] += (target - state.position[at]) * values.pull;
        if (values.reaction < 1.f)
        {
            state.position[at] = smoothPoint(state.previous[at], state.position[at], state.velocity[at], values.reaction);
        }

        // A point that touched a collider counts as touching for a few ticks, and the two after it for fewer.
        const bool touching = state.contact[at] != 0;
        state.contact[at] = 0;
        if (!touching && state.contactTime[at] > 0.f)
        {
            state.contactTime[at] -= tick;
        }
        const auto touch = [&]() {
            if (!collides || !pushOut(state.position[at], values.radius))
            {
                return;
            }
            state.contact[at] = 1;
            state.contactTime[at] = tick * 7.f;
            if (j + 1 <= count)
            {
                state.contactTime[at + 1] = std::max(state.contactTime[at + 1], tick * 3.5f);
            }
            if (j + 2 <= count)
            {
                state.contactTime[at + 2] = std::max(state.contactTime[at + 2], tick * 3.f);
            }
        };
        touch();

        if (settings.maxStretching < 1.f)
        {
            limitStretch(chain, state, j, length);
        }
        if (settings.axis2D > 0)
        {
            const vector3 axis = bone.world.rotate(
                settings.axis2D == 1 ? vector3{1.f, 0.f, 0.f}
                                     : (settings.axis2D == 2 ? vector3{0.f, 1.f, 0.f} : vector3{0.f, 0.f, 1.f}));
            state.position[at] -= axis * dot(state.position[at] - state.position[b], axis);
        }
        if (settings.angleLimit < 180.f)
        {
            limitAngle(chain, state, j);
        }
        // Holding the bone to its length and its angle may have put the point back in a
        // collider: out again, which is what shows when the two cannot both be had.
        touch();

        if (deflect && j < count)
        {
            // Each bone before a bend is laid toward the point past the bend.
            float strongest = 0.f;
            int before = 0;
            for (int s = 1; s < count; ++s)
            {
                const std::size_t source = static_cast<std::size_t>(s);
                if (chain.bendHold[source] <= 0)
                {
                    continue;
                }
                if (s <= j)
                {
                    before = s;
                    continue;
                }
                if (chain.bend[source] < strongest)
                {
                    continue;
                }
                strongest = chain.bend[source];
                const float along = static_cast<float>(j - before) / static_cast<float>(s - before);
                const vector3 toward = chain.bendAt[source] - state.position[b];
                const float size = toward.length();
                if (size > kTiny)
                {
                    const float share = settings.deflection * along * settings.deflectionFalloff.evaluate(along) * chain.bendSmooth[source];
                    state.position[at] = mix(state.position[at], state.position[b] + toward * (length / size), clamp01(share));
                }
            }
        }
    }

    // How each bone is turned onto its points: what the bones after it follow at the next tick.
    quaternion inherited = chain.bones[0].world;
    vector3 from = state.position[0];
    for (int i = 0; i < count; ++i)
    {
        const std::size_t at = static_cast<std::size_t>(i);
        const Values& values = chain.values[at + 1];
        const vector3 to =
            values.weight >= 1.f ? state.position[at + 1] : mix(chain.rest[at + 1] + slide, state.position[at + 1], values.weight);
        const quaternion turned = (turnBetween(inherited.rotate(chain.span[at + 1]), to - from) * inherited).normalized();
        state.referenceBefore[at] = state.reference[at];
        state.reference[at] =
            values.rotation < 1.f ? smoothTurn(state.reference[at], turned, state.turning[at], values.rotation) : turned;
        if (i + 1 < count)
        {
            inherited = (turned * chain.bones[at + 1].local).normalized();
        }
        from = to;
    }
}

// One tick of a chain, with its first bone at anchor.
void TailAnimator::Impl::run(Chain& chain, const vector3& anchor)
{
    const std::size_t count = chain.bones.size();
    const vector3 moved = anchor - chain.anchorTick;
    chain.anchorTick = anchor;
    vector3 carried{};
    if (settings.motionInfluence != 1.f)
    {
        carried = moved * (1.f - settings.motionInfluence);
        if (settings.motionInfluenceY < 1.f)
        {
            carried.y = moved.y * (1.f - settings.motionInfluenceY);
        }
    }
    vector3 kick{};
    if (settings.sustain > 0.f && count >= 2)
    {
        const float n = static_cast<float>(count);
        const std::size_t middle =
            static_cast<std::size_t>(clampTo(mix(n * 0.4f, n * 0.6f, settings.sustain), 1.f, n));
        vector3 speed = chain.live.push[middle];
        if (middle + 1 <= count)
        {
            speed += chain.live.push[middle + 1];
        }
        const Values& first = chain.values[1];
        // Less of it for a chain that already bounces.
        const float mild = 1.5f * mix(0.7f, 1.2f, clamp01(first.slithery)) * mix(1.f, 0.1f, clamp01(settings.springiness));
        kick = speed * (settings.sustain * mild * 2.f);
        const float most = chain.restLength[1];
        const float size = kick.length();
        if (size > most && size > kTiny)
        {
            kick = kick * (most / size);
        }
    }
    const bool deflect = settings.deflection > 0.f && (!shapes.empty() || !settings.deflectOnlyCollisions);
    if (deflect)
    {
        if (!chain.plainStarted)
        {
            chain.plain = chain.live;
            chain.bend.assign(count + 1, 0.f);
            chain.bendSmooth.assign(count + 1, 0.f);
            chain.bendSpeed.assign(count + 1, 0.f);
            chain.bendHold.assign(count + 1, 0);
            chain.bendAt.assign(count + 1, vector3{});
            chain.plainStarted = true;
        }
        step(chain, chain.plain, anchor, carried, kick, false);
        findBends(chain);
    }
    else
    {
        chain.plainStarted = false;
    }
    step(chain, chain.live, anchor, carried, kick, deflect);
    chain.offsetBefore = chain.offsetNow;
    for (std::size_t j = 0; j <= count; ++j)
    {
        chain.offsetNow[j] = chain.live.position[j] - anchor;
    }
}

// Turns and moves the bones onto the points, between the last two ticks.
void TailAnimator::Impl::write(Chain& chain, float between, float total)
{
    const std::size_t count = chain.bones.size();
    for (std::size_t j = 0; j <= count; ++j)
    {
        const vector3 moved = chain.anchor + mix(chain.offsetBefore[j], chain.offsetNow[j], between);
        const float weight = clamp01(chain.values[j].weight * total);
        chain.shown[j] = weight >= 1.f ? moved : mix(chain.rest[j], moved, weight);
    }
    chain.shown[0] = chain.rest[0];
    quaternion inherited = chain.bones[0].world;
    quaternion above = chain.parentWorld;
    for (std::size_t i = 0; i < count; ++i)
    {
        Bone& bone = chain.bones[i];
        const quaternion turned =
            (turnBetween(inherited.rotate(chain.span[i + 1]), chain.shown[i + 1] - chain.shown[i]) * inherited).normalized();
        bone.node->setRotation((above.conjugated() * turned).normalized());
        BonePose pose;
        pose.bone = bone.node->name();
        if (i > 0)
        {
            // Moved as well: a bone may be longer or shorter than the animation has it.
            bone.node->setPosition(unscaled(above.conjugated().rotate(chain.shown[i] - chain.shown[i - 1]), chain.bones[i - 1].scale));
            pose.hasPosition = true;
        }
        // Read back: the node may store them another way than they were given.
        bone.written = bone.node->rotation();
        bone.writtenPosition = bone.node->position();
        bone.hasWritten = true;
        pose.rotation = bone.written;
        pose.position = bone.writtenPosition;
        poses.push_back(std::move(pose));
        above = turned;
        if (i + 1 < count)
        {
            inherited = (turned * chain.bones[i + 1].local).normalized();
        }
    }
}

TailAnimator::TailAnimator() : NodeObject(NodeObjectKind::TailAnimator), m_impl(std::make_unique<Impl>()) {}

TailAnimator::~TailAnimator()
{
    m_impl->release(this);
}

void TailAnimator::onDetached()
{
    m_impl->release(this);
}

void TailAnimator::setSettings(const TailAnimatorSettings& settings)
{
    Impl& m = *m_impl;
    // The bones' ends and what is reached for are found when the bones are.
    const bool again = !samePosition(settings.endOffset, m.settings.endOffset) || settings.ikTarget != m.settings.ikTarget ||
                       settings.wavingCycle != m.settings.wavingCycle;
    TailAnimatorSettings s = settings;
    s.slithery = clampTo(s.slithery, 0.f, 1.2f);
    s.curling = clamp01(s.curling);
    s.springiness = clamp01(s.springiness);
    s.reactionSpeed = clamp01(s.reactionSpeed);
    s.rotationRelevancy = clamp01(s.rotationRelevancy);
    s.sustain = clamp01(s.sustain);
    s.unifyBendiness = clamp01(s.unifyBendiness);
    s.weight = clamp01(s.weight);
    s.maxStretching = clamp01(s.maxStretching);
    s.angleLimit = clampTo(s.angleLimit, 1.f, 181.f);
    s.limitSmoothing = clamp01(s.limitSmoothing);
    s.motionInfluence = clampTo(s.motionInfluence, 0.f, 1.5f);
    s.motionInfluenceY = clamp01(s.motionInfluenceY);
    s.axis2D = s.axis2D < 0 ? 0 : (s.axis2D > 3 ? 3 : s.axis2D);
    s.lengthMultiplier = std::max(s.lengthMultiplier, 0.f);
    s.wavingSpeed = std::max(s.wavingSpeed, 0.f);
    s.windGusts = clamp01(s.windGusts);
    s.windTurbulence = std::max(s.windTurbulence, 0.f);
    s.windSpeed = std::max(s.windSpeed, 0.f);
    s.radius = std::max(s.radius, 0.f);
    s.slippery = clamp01(s.slippery);
    s.reflect = clamp01(s.reflect);
    s.deflection = clamp01(s.deflection);
    s.deflectionAngle = clampTo(s.deflectionAngle, 1.f, 89.f);
    s.deflectionSmooth = clamp01(s.deflectionSmooth);
    s.ikBlend = clamp01(s.ikBlend);
    s.ikIterations = s.ikIterations < 1 ? 1 : (s.ikIterations > 32 ? 32 : s.ikIterations);
    s.ikWeight = clamp01(s.ikWeight);
    s.ikAngleLimit = clampTo(s.ikAngleLimit, 0.f, 181.f);
    s.updateRate = clampTo(s.updateRate, 10.f, 240.f);
    s.maxDistance = std::max(s.maxDistance, 0.f);
    s.fadeTime = std::max(s.fadeTime, 0.f);
    m.settings = std::move(s);
    m.valuesStale = true;
    if (again)
    {
        m.bound = false;
    }
}

const TailAnimatorSettings& TailAnimator::settings() const
{
    return m_impl->settings;
}

void TailAnimator::setChains(std::vector<TailChain> chains)
{
    m_impl->chainEntries = std::move(chains);
    m_impl->bound = false;
}

const std::vector<TailChain>& TailAnimator::chains() const
{
    return m_impl->chainEntries;
}

void TailAnimator::setColliders(std::vector<TailCollider> colliders)
{
    m_impl->colliderEntries = std::move(colliders);
    m_impl->bound = false;
}

const std::vector<TailCollider>& TailAnimator::colliders() const
{
    return m_impl->colliderEntries;
}

void TailAnimator::setWeight(float weight)
{
    m_impl->settings.weight = clamp01(weight);
    m_impl->valuesStale = true;
}

float TailAnimator::weight() const
{
    return m_impl->settings.weight;
}

void TailAnimator::setIkTargetPosition(const vector3& position)
{
    m_impl->reachPoint = position;
    m_impl->hasReachPoint = true;
}

void TailAnimator::clearIkTargetPosition()
{
    m_impl->hasReachPoint = false;
}

void TailAnimator::resetSimulation()
{
    for (Impl::Chain& chain : m_impl->chains)
    {
        chain.started = false;
    }
}

int TailAnimator::resolvedChainCount() const
{
    return static_cast<int>(m_impl->chains.size());
}

int TailAnimator::simulatedBoneCount() const
{
    int count = 0;
    for (const Impl::Chain& chain : m_impl->chains)
    {
        count += static_cast<int>(chain.bones.size());
    }
    return count;
}

int TailAnimator::resolvedColliderCount() const
{
    return static_cast<int>(m_impl->shapes.size());
}

bool TailAnimator::pointPosition(const std::string& name, vector3& out) const
{
    for (const Impl::Chain& chain : m_impl->chains)
    {
        for (std::size_t i = 0; i < chain.bones.size(); ++i)
        {
            if (chain.started && chain.bones[i].node && chain.bones[i].node->name() == name)
            {
                out = chain.shown[i];
                return true;
            }
        }
    }
    return false;
}

bool TailAnimator::tipPosition(const std::string& start, vector3& out) const
{
    for (const Impl::Chain& chain : m_impl->chains)
    {
        if (chain.started && chain.start == start)
        {
            out = chain.shown.back();
            return true;
        }
    }
    return false;
}

void TailAnimator::update(float dt)
{
    Impl& m = *m_impl;
    Node* own = node();
    if (!own)
    {
        return;
    }
    Scene* scene = own->scene();
    const std::uint64_t version = scene ? scene->structureVersion() : 0;
    if (!m.bound || m.boundScene != scene || m.boundVersion != version)
    {
        // The nodes kept may be gone: found again by name. What this object wrote on the
        // ones it had is taken back first, so the pose found is the animation's.
        for (Impl::Chain& chain : m.chains)
        {
            if (m.boundScene == scene && m.boundVersion == version)
            {
                m.restore(chain);
            }
        }
        m.bind(*this);
        m.boundScene = scene;
        m.boundVersion = version;
    }
    if (m.chains.empty())
    {
        return;
    }
    dt = std::max(dt, 0.f);

    // Far from the camera it fades to the animation and stops.
    float wanted = 1.f;
    if (m.settings.maxDistance > 0.f && scene)
    {
        const Camera* camera = scene->camera();
        const Node* eye = camera ? camera->node() : nullptr;
        if (eye)
        {
            const vector3 away =
                originOf(eye->worldMatrix()) - originOf(m.chains.front().bones.front().node->worldMatrix());
            wanted = away.length() > m.settings.maxDistance ? 0.f : 1.f;
        }
    }
    if (m.settings.fadeTime > 1.0e-4f)
    {
        const float pace = dt / m.settings.fadeTime;
        m.fade = wanted > m.fade ? std::min(m.fade + pace, wanted) : std::max(m.fade - pace, wanted);
    }
    else
    {
        m.fade = wanted;
    }
    const float total = m.settings.weight * m.fade;
    if (total <= 0.f)
    {
        if (!m.idle)
        {
            for (Impl::Chain& chain : m.chains)
            {
                m.capture(chain);
                for (Impl::Bone& bone : chain.bones)
                {
                    bone.hasWritten = false;
                }
                chain.started = false;
            }
            if (m.animator && m.handed)
            {
                m.animator->setBonePoses(this, {});
                m.handed = false;
            }
            m.idle = true;
        }
        return;
    }
    m.idle = false;

    const float tick = 1.f / m.settings.updateRate;
    m.tick = tick;
    const float before = m.clock;
    m.clock += dt;
    int ticks = 0;
    while (m.clock >= tick && ticks < kMaxTicks)
    {
        m.clock -= tick;
        ++ticks;
    }
    if (m.clock >= tick)
    {
        // A long frame: the rest is dropped, not run later.
        m.clock = std::fmod(m.clock, tick);
    }
    // Between two ticks the points are shown part of the way from the last tick to this one.
    const float between = m.clock / tick;
    m.windTime += dt * m.settings.windSpeed;
    m.placeShapes();

    m.poses.clear();
    for (Impl::Chain& chain : m.chains)
    {
        if (m.valuesStale || chain.values.size() != chain.bones.size() + 1)
        {
            m.readValues(chain);
        }
        m.begin(chain, dt);
        if (!chain.started)
        {
            chain.live.start(chain.rest, chain.bones);
            chain.plainStarted = false;
            chain.anchorBefore = chain.anchor;
            chain.anchorTick = chain.anchor;
            for (std::size_t j = 0; j < chain.rest.size(); ++j)
            {
                chain.offsetNow[j] = chain.rest[j] - chain.anchor;
            }
            chain.offsetBefore = chain.offsetNow;
            chain.started = true;
            if (m.settings.prewarm)
            {
                const int settle = 60 + static_cast<int>(chain.bones.size()) / 2;
                for (int i = 0; i < settle; ++i)
                {
                    m.run(chain, chain.anchor);
                }
                chain.offsetBefore = chain.offsetNow;
            }
        }
        const vector3 jump = chain.anchor - chain.anchorBefore;
        if (jump.lengthSquared() > kJump * kJump)
        {
            chain.live.shift(jump);
            if (chain.plainStarted)
            {
                chain.plain.shift(jump);
            }
            chain.anchorTick += jump;
            chain.anchorBefore = chain.anchor;
        }
        for (int i = 1; i <= ticks; ++i)
        {
            // Where the first bone was when this tick fell, between the last frame and this one.
            const float share = dt > 0.f ? clamp01((static_cast<float>(i) * tick - before) / dt) : 1.f;
            m.run(chain, mix(chain.anchorBefore, chain.anchor, share));
        }
        chain.anchorBefore = chain.anchor;
        m.write(chain, between, m.fade);
    }
    m.valuesStale = false;

    if (m.animator)
    {
        // The skin is posed from the clip, not from the nodes: the Animator is told.
        m.animator->setBonePoses(this, m.poses);
        m.handed = !m.poses.empty();
    }
}

} // namespace mh
