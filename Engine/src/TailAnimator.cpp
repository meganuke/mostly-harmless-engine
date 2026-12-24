#include "MostlyHarmless/TailAnimator.h"

#include "TailFrame.h"
#include "TailMath.h"

#include "MostlyHarmless/Animator.h"
#include "MostlyHarmless/Collider.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/PhysicsWorld.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/SoftBody.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <utility>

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

const char* tailFirstBoneName(TailFirstBone first)
{
    switch (first)
    {
    case TailFirstBone::Turn:
        return "turn";
    case TailFirstBone::Anchor:
        return "anchor";
    case TailFirstBone::Free:
        return "free";
    }
    return "turn";
}

bool tailFirstBoneFromName(const std::string& name, TailFirstBone& first)
{
    for (const TailFirstBone each : {TailFirstBone::Turn, TailFirstBone::Anchor, TailFirstBone::Free})
    {
        if (name == tailFirstBoneName(each))
        {
            first = each;
            return true;
        }
    }
    return false;
}

const char* tailCollisionShapeName(TailCollisionShape shape)
{
    return shape == TailCollisionShape::Chain ? "chain" : "points";
}

bool tailCollisionShapeFromName(const std::string& name, TailCollisionShape& shape)
{
    for (const TailCollisionShape each : {TailCollisionShape::Points, TailCollisionShape::Chain})
    {
        if (name == tailCollisionShapeName(each))
        {
            shape = each;
            return true;
        }
    }
    return false;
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

using namespace tail;

// A character that moves further than this between two updates has jumped (a respawn): the
// points go with it instead of being dragged across.
constexpr float kJump = 1.f;
// The share of the way a soft correction goes in a tick.
constexpr float kSoft = 0.02f;
// Gravity and wind are set in numbers near 1; this brings them to what a point is moved by.
constexpr float kForce = 1.f / 40.f;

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
    void value(const char* key, TailFirstBone& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!found->is_string() || !tailFirstBoneFromName(found->get<std::string>(), out))
            {
                refuse(key);
            }
        }
    }
    void value(const char* key, TailCollisionShape& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!found->is_string() || !tailCollisionShapeFromName(found->get<std::string>(), out))
            {
                refuse(key);
            }
        }
    }
    void value(const char* key, vector2& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            if (!found->is_array() || found->size() != 2 || !(*found)[0].is_number() || !(*found)[1].is_number())
            {
                refuse(key);
                return;
            }
            out.x = (*found)[0].get<float>();
            out.y = (*found)[1].get<float>();
        }
    }
    void value(const char* key, std::uint32_t& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            const double number = found->is_number() ? found->get<double>() : -1.0;
            number >= 0.0 && number <= 4294967295.0 ? void(out = static_cast<std::uint32_t>(number)) : refuse(key);
        }
    }
    void value(const char* key, std::vector<std::string>& out)
    {
        if (const nlohmann::json* found = at(key))
        {
            std::vector<std::string> names;
            bool good = found->is_array();
            for (std::size_t i = 0; good && i < found->size(); ++i)
            {
                good = (*found)[i].is_string();
                if (good)
                {
                    names.push_back((*found)[i].get<std::string>());
                }
            }
            good ? void(out = std::move(names)) : refuse(key);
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
    void value(const char* key, TailFirstBone& in) { json[key] = tailFirstBoneName(in); }
    void value(const char* key, TailCollisionShape& in) { json[key] = tailCollisionShapeName(in); }
    void value(const char* key, vector2& in) { json[key] = nlohmann::json::array({number(in.x), number(in.y)}); }
    void value(const char* key, std::uint32_t& in) { json[key] = in; }
    void value(const char* key, std::vector<std::string>& in)
    {
        if (!in.empty())
        {
            json[key] = in;
        }
    }
};

// Every setting with the key a scene file has it under.
template <typename Visitor>
void eachSetting(TailAnimatorSettings& s, Visitor& visit)
{
    visit.value("firstBone", s.firstBone);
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
    visit.value("tangle", s.tangle);
    visit.value("rollLag", s.rollLag);
    visit.value("weight", s.weight);
    visit.value("weightCurve", s.weightCurve);
    visit.value("ignoreAnimation", s.ignoreAnimation);
    visit.value("maxStretching", s.maxStretching);
    visit.value("angleLimit", s.angleLimit);
    visit.value("angleLimitAxis", s.angleLimitAxis);
    visit.value("angleLimitRange", s.angleLimitRange);
    visit.value("limitSmoothing", s.limitSmoothing);
    visit.value("motionInfluence", s.motionInfluence);
    visit.value("motionInfluenceY", s.motionInfluenceY);
    visit.value("axis2D", s.axis2D);
    visit.value("rotationOnly", s.rotationOnly);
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
    visit.value("windInfluence", s.windInfluence);
    visit.value("radius", s.radius);
    visit.value("radiusFromLength", s.radiusFromLength);
    visit.value("radiusCurve", s.radiusCurve);
    visit.value("collisionShape", s.collisionShape);
    visit.value("slippery", s.slippery);
    visit.value("slipperyCurve", s.slipperyCurve);
    visit.value("reflect", s.reflect);
    visit.value("reflectCurve", s.reflectCurve);
    visit.value("collisionDamping", s.collisionDamping);
    visit.value("collisionDampingCurve", s.collisionDampingCurve);
    visit.value("cheapCollision", s.cheapCollision);
    visit.value("collide2D", s.collide2D);
    visit.value("collideChains", s.collideChains);
    visit.value("collideWorld", s.collideWorld);
    visit.value("worldLayers", s.worldLayers);
    visit.value("worldIgnore", s.worldIgnore);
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
    visit.value("ikWeightCurve", s.ikWeightCurve);
    visit.value("ikAngleLimit", s.ikAngleLimit);
    visit.value("ikAngleLimitCurve", s.ikAngleLimitCurve);
    visit.value("ikTwistLimit", s.ikTwistLimit);
    visit.value("ikInvert", s.ikInvert);
    visit.value("ikContinuous", s.ikContinuous);
    visit.value("ikSmoothing", s.ikSmoothing);
    visit.value("ikStretch", s.ikStretch);
    visit.value("ikStretchCurve", s.ikStretchCurve);
    visit.value("ikAlignEnd", s.ikAlignEnd);
    visit.value("timeScale", s.timeScale);
    visit.value("updateRate", s.updateRate);
    visit.value("maxTicks", s.maxTicks);
    visit.value("prewarm", s.prewarm);
    visit.value("maxDistance", s.maxDistance);
    visit.value("distanceMargin", s.distanceMargin);
    visit.value("distanceFrom", s.distanceFrom);
    visit.value("distanceFlat", s.distanceFlat);
    visit.value("onlyWhenVisible", s.onlyWhenVisible);
    visit.value("skinOnly", s.skinOnly);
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
        float slippery = 1.f;
        float reflect = 0.f;
        float damping = 0.f;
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
        // The node's name when it was found: the node may be gone when someone asks by name.
        std::string name;
        // How it was when it was first found.
        quaternion bind;
        vector3 bindPosition{};
        // What the animation gave it, and what this object last wrote over it.
        quaternion animated;
        vector3 animatedPosition{};
        vector3 localScale{1.f, 1.f, 1.f};
        quaternion written;
        vector3 writtenPosition{};
        bool hasWritten = false;
        // This frame, before the motion: the animation's or, with ignoreAnimation, the first
        // pose it had; then with the first bone's swing and the reach.
        quaternion posed;
        vector3 posedPosition{};
        quaternion local;
        quaternion world;
        vector3 scale{1.f, 1.f, 1.f};
        // ikContinuous: how far the reach had turned it.
        quaternion bent;
        // What it is given.
        quaternion out;
        vector3 outPosition{};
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
        // How much of a touch each point feels: at once, or slowly with collisionDamping.
        std::vector<float> touch;
        std::vector<quaternion> reference;
        std::vector<quaternion> referenceBefore;
        std::vector<quaternion> turning;
        // rollLag: each bone as it rolls, and how many degrees behind its turn that is, at the
        // last tick and at the one before.
        std::vector<quaternion> rolled;
        std::vector<float> roll;
        std::vector<float> rollBefore;

        void start(const std::vector<vector3>& rest, const std::vector<Bone>& bones)
        {
            position = rest;
            previous = rest;
            velocity.assign(rest.size(), vector3{});
            push.assign(rest.size(), vector3{});
            contactTime.assign(rest.size(), 0.f);
            contact.assign(rest.size(), 0);
            touch.assign(rest.size(), 0.f);
            reference.resize(bones.size());
            for (std::size_t i = 0; i < bones.size(); ++i)
            {
                reference[i] = bones[i].world;
            }
            referenceBefore = reference;
            rolled = reference;
            turning.assign(bones.size(), quaternion{0.f, 0.f, 0.f, 0.f});
            roll.assign(bones.size(), 0.f);
            rollBefore = roll;
        }

        // Takes the first `count` bones of a chain that was cut or made longer as they were
        // moving; the points after them go on from the last one it takes.
        void inherit(const State& from, std::size_t count)
        {
            count = std::min({count, from.reference.size(), reference.size()});
            if (count == 0)
            {
                return;
            }
            const vector3 shifted = from.position[count] - position[count];
            for (std::size_t i = 0; i < position.size(); ++i)
            {
                if (i <= count)
                {
                    position[i] = from.position[i];
                    previous[i] = from.previous[i];
                    velocity[i] = from.velocity[i];
                    push[i] = from.push[i];
                }
                else
                {
                    position[i] += shifted;
                    previous[i] = position[i];
                }
            }
            for (std::size_t i = 0; i < count; ++i)
            {
                reference[i] = from.reference[i];
                referenceBefore[i] = from.referenceBefore[i];
                rolled[i] = from.rolled[i];
                roll[i] = from.roll[i];
                rollBefore[i] = from.rollBefore[i];
            }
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
        // How long each bone is at rest in the world ([j] from point j-1 to j), and all of them,
        // at the scale the first bone's parent had in the world when they were measured.
        std::vector<float> restLength;
        float length = 0.f;
        vector3 measuredScale{1.f, 1.f, 1.f};
        // The first bone's parent mirrors (a scale below zero): the bones' turns are kept as
        // they are in the world, the mirror of what the nodes hold.
        bool mirrored = false;

        // The chain of this object its first bone hangs from, the bone of it, the nodes
        // between, and how many chains there are above it. -1: from none.
        int base = -1;
        int baseBone = 0;
        std::vector<const Node*> links;
        int level = 0;
        bool carries = false;
        // Where its bones are once moved, for the chains that hang from it.
        std::vector<Matrix4> placed;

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
        // A chain that was cut or made longer: how many of the bones before go on as they were.
        State before;
        std::size_t inherits = 0;
        // Where each point is from the first bone, at the last tick and at the one before.
        std::vector<vector3> offsetNow;
        std::vector<vector3> offsetBefore;
        // The first bone's place this frame, the frame before, and at the last tick.
        vector3 anchor{};
        vector3 anchorBefore{};
        vector3 anchorTick{};

        // This frame, before the motion. The parent's matrix is read from its node; with a
        // base it is worked out from the bone it hangs from and what is between.
        Matrix4 parentMatrix = Matrix4::identity();
        Matrix4 linkMatrix = Matrix4::identity();
        quaternion parentWorld;
        vector3 parentOrigin{};
        vector3 parentScale{1.f, 1.f, 1.f};
        // Where the animation puts each point.
        std::vector<vector3> rest;
        // [j]: from point j-1 to point j along bone j-1's axes, in metres.
        std::vector<vector3> span;
        // Where each point is shown.
        std::vector<vector3> shown;
        vector3 sceneWind{};
        vector3 wind{};
        // ikSmoothing: the point reached for, as it is followed.
        vector3 goal{};
        vector3 goalSpeed{};
        bool goalStarted = false;
        bool bentStarted = false;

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
    // The chains by level: one that hangs from another comes after it.
    std::vector<std::size_t> order;
    std::vector<Shape> shapes;
    Node* reachNode = nullptr;
    Node* distanceNode = nullptr;
    // collideWorld: whose colliders are passed through.
    std::vector<const Node*> ignored;
    bool hasReachPoint = false;
    vector3 reachPoint{};
    bool valuesStale = true;
    // No weight, or too far: the bones are the animation's.
    bool idle = false;
    bool fadedOut = false;
    bool tooFar = false;
    // onlyWhenVisible: it was out of view the last time.
    bool hidden = false;
    float clock = 0.f;
    float tick = 1.f / 60.f;
    float windTime = 0.f;
    float fade = 1.f;
    bool handed = false;
    std::vector<BonePose> poses;

    // This update, from prepare to apply.
    bool working = false;
    bool resumed = false;
    float elapsed = 0.f;
    float clockBefore = 0.f;
    int ticks = 0;
    PhysicsWorld* physics = nullptr;
    bool hasGoal = false;
    bool goalTurns = false;
    vector3 goal{};
    quaternion goalTurn;

    void release(const TailAnimator* owner);
    void bind(TailAnimator& owner);
    bool addChain(Node& character, const TailChain& entry, std::size_t index);
    void hangChains();
    void readValues(Chain& chain) const;
    void placeShapes();
    void capture(Chain& chain) const;
    void restore(Chain& chain) const;
    bool inView(const TailFrame& frame) const;
    void forward(Chain& chain) const;
    void bendTo(Chain& chain, const std::vector<quaternion>& before, std::size_t effector, const vector3& target) const;
    void reach(Chain& chain) const;
    void begin(Chain& chain);
    void run(std::size_t index, const vector3& anchor);
    void step(std::size_t index, State& state, const vector3& anchor, const vector3& carried, const vector3& kick, bool deflect) const;
    void collide(std::size_t index, State& state, std::size_t at, const vector3& was) const;
    void findBends(Chain& chain) const;
    void limitStretch(const vector3& base, vector3& point, float length) const;
    void limitAngle(const Chain& chain, State& state, std::size_t at) const;
    float gapTo(const Shape& shape, const vector3& point, vector3& normal) const;
    bool pushOut(vector3& point, float radius) const;
    bool pushEdgeOut(const vector3& from, float fromRadius, vector3& to, float toRadius) const;
    bool pushOutOfWorld(const vector3* from, const vector3& was, vector3& point, float radius) const;
    bool pushOutOfChains(std::size_t index, std::size_t at, vector3& point) const;
    vector3 smoothPoint(const vector3& from, const vector3& to, vector3& velocity, float speed) const;
    quaternion smoothTurn(const quaternion& from, const quaternion& to, quaternion& velocity, float speed) const;
    void write(Chain& chain) const;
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
    order.clear();
    shapes.clear();
    ignored.clear();
    animator = nullptr;
    reachNode = nullptr;
    distanceNode = nullptr;
    working = false;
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
    if (entry.end.empty())
    {
        for (Node* each = first; each; each = firstChild(*each))
        {
            nodes.push_back(each);
        }
    }
    else if (entry.end == entry.start)
    {
        nodes.push_back(first);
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
        bone.bind = each->rotation();
        bone.bindPosition = each->position();
        bone.animated = bone.bind;
        bone.animatedPosition = bone.bindPosition;
        chain.bones.push_back(bone);
    }
    const std::size_t count = chain.bones.size();
    Node& last = *nodes.back();
    if (!isZero(settings.endOffset))
    {
        chain.tipLocal = settings.endOffset;
        chain.tipSet = true;
    }
    else
    {
        // A first child right on the bone (a node hung from it) says nothing of where it ends.
        const Node* beyond = firstChild(last);
        const Node* above = last.parent();
        if (beyond && beyond->position().lengthSquared() >= 1.0e-12f)
        {
            chain.tipLocal = beyond->position();
        }
        else if (above)
        {
            // As far as the bone before is long, the way that one points.
            const vector3 scale = worldScaleOf(last.worldMatrix());
            if (std::min({std::fabs(scale.x), std::fabs(scale.y), std::fabs(scale.z)}) > 1.0e-6f)
            {
                const vector3 along = originOf(last.worldMatrix()) - originOf(above->worldMatrix());
                chain.tipLocal = unscaled(worldRotation(last).conjugated().rotate(along), scale);
            }
            else
            {
                // With no size in the world there is nothing to measure there: the same from
                // where the bone is under its parent.
                chain.tipLocal = unscaled(last.rotation().conjugated().rotate(last.position()), last.scale());
            }
        }
    }
    if (chain.tipLocal.lengthSquared() < 1.0e-12f)
    {
        chain.tipLocal = {0.f, 0.05f, 0.f};
    }
    {
        const Node* over = nodes.front()->parent();
        chain.measuredScale = over ? worldScaleOf(over->worldMatrix()) : vector3{1.f, 1.f, 1.f};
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

// Which chain each chain hangs from, and the order they are worked out in.
void TailAnimator::Impl::hangChains()
{
    std::unordered_map<const Node*, std::pair<int, int>> boneOf;
    for (std::size_t c = 0; c < chains.size(); ++c)
    {
        for (std::size_t b = 0; b < chains[c].bones.size(); ++b)
        {
            boneOf.emplace(chains[c].bones[b].node, std::make_pair(static_cast<int>(c), static_cast<int>(b)));
        }
    }
    for (Chain& chain : chains)
    {
        chain.base = -1;
        chain.links.clear();
        chain.level = 0;
        chain.carries = false;
    }
    for (Chain& chain : chains)
    {
        for (const Node* above = chain.bones[0].node->parent(); above; above = above->parent())
        {
            const auto found = boneOf.find(above);
            if (found != boneOf.end())
            {
                chain.base = found->second.first;
                chain.baseBone = found->second.second;
                break;
            }
            chain.links.push_back(above);
        }
        if (chain.base < 0)
        {
            chain.links.clear();
        }
        else
        {
            chains[static_cast<std::size_t>(chain.base)].carries = true;
            std::reverse(chain.links.begin(), chain.links.end());
        }
    }
    for (Chain& chain : chains)
    {
        // A chain's base starts further up the tree than it does, so this ends.
        for (int base = chain.base; base >= 0; base = chains[static_cast<std::size_t>(base)].base)
        {
            ++chain.level;
        }
    }
    order.resize(chains.size());
    for (std::size_t c = 0; c < chains.size(); ++c)
    {
        order[c] = c;
    }
    std::stable_sort(order.begin(), order.end(), [this](std::size_t a, std::size_t b) {
        return chains[a].level < chains[b].level;
    });
}

void TailAnimator::Impl::bind(TailAnimator& owner)
{
    // Kept as numbers to compare with: the nodes and the Animator they point at may be gone.
    const Animator* before = animator;
    std::vector<Chain> old = std::move(chains);
    chains.clear();
    order.clear();
    shapes.clear();
    ignored.clear();
    animator = nullptr;
    reachNode = nullptr;
    distanceNode = nullptr;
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
    // Above this node's parent, a child with an Animator and a tree of its own is a creature
    // by itself: it is another one's, and passed by, when the bones the chains start at are
    // in the branch this node is in.
    Node* character = nullptr;
    const Node* branch = nullptr;
    for (Node* level = own; level && !character; branch = level, level = level->parent())
    {
        if (Animator* found = animatorOn(*level))
        {
            animator = found;
            character = level;
            break;
        }
        const bool beside = level == own || level == own->parent();
        for (const auto& child : level->children())
        {
            Animator* found = child ? animatorOn(*child) : nullptr;
            if (!found)
            {
                continue;
            }
            if (!beside && !child->children().empty())
            {
                bool ownBones = false;
                for (const TailChain& entry : chainEntries)
                {
                    ownBones = ownBones || (!entry.start.empty() && branch->find(entry.start));
                }
                if (ownBones)
                {
                    continue;
                }
            }
            animator = found;
            character = level;
            break;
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
        // over each time, nor take the pose it was last given for the animation's. One that
        // was cut or made longer goes on with the bones it still has.
        Chain& fresh = chains.back();
        for (Chain& kept : old)
        {
            if (kept.start != fresh.start)
            {
                continue;
            }
            std::size_t common = 0;
            while (common < kept.bones.size() && common < fresh.bones.size() &&
                   kept.bones[common].node == fresh.bones[common].node)
            {
                ++common;
            }
            if (common == 0)
            {
                continue;
            }
            if (common < kept.bones.size() || common < fresh.bones.size())
            {
                for (std::size_t b = 0; b < common; ++b)
                {
                    fresh.bones[b] = kept.bones[b];
                }
                if (kept.started)
                {
                    fresh.before = std::move(kept.live);
                    fresh.inherits = common;
                    fresh.anchorBefore = kept.anchorBefore;
                    fresh.anchorTick = kept.anchorTick;
                }
                if (kept.cycle == fresh.cycle)
                {
                    fresh.waveTime = kept.waveTime;
                    fresh.waveCosTime = kept.waveCosTime;
                }
                kept.bones.clear();
                break;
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
        for (Bone& bone : fresh.bones)
        {
            bone.name = bone.node->name();
        }
    }
    if (chains.empty() && handed)
    {
        // With no chain left the skin is the animation's again.
        Animator::dropBonePoses(&owner);
        handed = false;
    }
    hangChains();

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
    distanceNode = find(settings.distanceFrom);
    if (settings.collideWorld)
    {
        // The body the character moves with may be on a node over the one with the Animator:
        // the nearest character controller, or with none the nearest body that is not static.
        // What is over that one (a lift, a vehicle it rides) is the world.
        const Node* body = nullptr;
        const Node* walker = nullptr;
        for (const Node* above = character; above && !walker; above = above->parent())
        {
            for (const auto& object : above->objects())
            {
                const Collider* collider = object ? object->asCollider() : nullptr;
                if (object && object->asCharacterController())
                {
                    walker = above;
                }
                else if (!body && collider && collider->motionType() != MotionType::Static)
                {
                    body = above;
                }
            }
        }
        ignored.push_back(walker ? walker : (body ? body : character));
        for (const std::string& name : settings.worldIgnore)
        {
            if (const Node* found = find(name))
            {
                ignored.push_back(found);
            }
        }
    }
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
        const float radius = settings.radiusFromLength > 0.f
                                 ? settings.radiusFromLength * chain.restLength[std::max<std::size_t>(j, 1)]
                                 : settings.radius;
        values.radius = std::max(radius * settings.radiusCurve.evaluate(t), 0.f);
        values.slippery = clamp01(settings.slippery * settings.slipperyCurve.evaluate(t));
        values.reflect = clamp01(settings.reflect * settings.reflectCurve.evaluate(t));
        values.damping = clamp01(settings.collisionDamping * settings.collisionDampingCurve.evaluate(t));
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

// How far a point is outside a collider's surface, negative inside, and the way out of it.
float TailAnimator::Impl::gapTo(const Shape& shape, const vector3& point, vector3& normal) const
{
    const auto flat = [this](vector3 way) {
        if (settings.collide2D)
        {
            way.z = 0.f;
        }
        return way;
    };
    switch (shape.shape)
    {
    case TailColliderShape::Sphere:
    case TailColliderShape::Capsule:
    {
        vector3 centre = shape.centre;
        if (shape.shape == TailColliderShape::Capsule)
        {
            // The nearest of its middle line, or of that line's outline in 2D.
            const vector3 axis = flat(shape.axisY);
            const float size = dot(axis, axis);
            const float half = shape.height * 0.5f;
            const float along = size > kTiny ? dot(flat(point - shape.centre), axis) / size : 0.f;
            centre = shape.centre + shape.axisY * clampTo(along, -half, half);
        }
        const vector3 away = flat(point - centre);
        const float distance = away.length();
        if (distance > kTiny)
        {
            normal = away / distance;
        }
        else
        {
            // On the centre itself any way out will do; along a capsule's axis is not one.
            normal = flat(shape.shape == TailColliderShape::Capsule ? shape.axisX : shape.axisY).normalized();
            normal = isZero(normal) ? vector3{0.f, 1.f, 0.f} : normal;
        }
        return distance - shape.radius;
    }
    case TailColliderShape::Box:
    {
        const vector3 from = point - shape.centre;
        const vector3 axes[3] = {shape.axisX, shape.axisY, shape.axisZ};
        const float half[3] = {shape.halfSize.x, shape.halfSize.y, shape.halfSize.z};
        vector3 out{};
        // Of the faces it is behind, the nearest.
        float inside = -1.0e9f;
        vector3 face{0.f, 1.f, 0.f};
        for (int i = 0; i < 3; ++i)
        {
            // In 2D the side that faces the camera has no depth to get out through.
            if (settings.collide2D && std::fabs(axes[i].z) > 0.7f)
            {
                continue;
            }
            const float at = dot(flat(from), axes[i]);
            const float over = std::fabs(at) - half[i];
            const vector3 way = axes[i] * (at < 0.f ? -1.f : 1.f);
            if (over > 0.f)
            {
                out += way * over;
            }
            if (over > inside)
            {
                inside = over;
                face = way;
            }
        }
        out = flat(out);
        const float distance = out.length();
        if (distance > kTiny)
        {
            normal = out / distance;
            return distance;
        }
        normal = flat(face).normalized();
        return inside;
    }
    case TailColliderShape::Plane:
        normal = flat(shape.axisY).normalized();
        normal = isZero(normal) ? shape.axisY : normal;
        return dot(flat(point - shape.centre), normal);
    }
    normal = {0.f, 1.f, 0.f};
    return 1.0e9f;
}

// Moves a point of that radius out of every collider. True when one of them moved it.
bool TailAnimator::Impl::pushOut(vector3& point, float radius) const
{
    bool pushed = false;
    for (const Shape& shape : shapes)
    {
        vector3 normal;
        const float gap = gapTo(shape, point, normal);
        if (gap < radius)
        {
            point += normal * (radius - gap);
            pushed = true;
            if (settings.cheapCollision)
            {
                break;
            }
        }
    }
    return pushed;
}

// Moves the far end of a bone until the whole of it is out of every collider. A collider the
// near end is in is left alone there: that end is the bone before's.
bool TailAnimator::Impl::pushEdgeOut(const vector3& from, float fromRadius, vector3& to, float toRadius) const
{
    constexpr float kNear = 0.15f;
    bool pushed = false;
    for (const Shape& shape : shapes)
    {
        for (int pass = 0; pass < 2; ++pass)
        {
            vector3 normal;
            const vector3 along = to - from;
            const float reach = along.length() * 0.5f + std::max(fromRadius, toRadius);
            if (gapTo(shape, from + along * 0.5f, normal) > reach)
            {
                break;
            }
            // The gap is a convex function along the bone: its least is found by thirds.
            const auto gapAt = [&](float s, vector3& way) {
                return gapTo(shape, from + along * s, way) - mix(fromRadius, toRadius, s);
            };
            float low = 0.f;
            float high = 1.f;
            for (int cut = 0; cut < 12; ++cut)
            {
                const float a = low + (high - low) / 3.f;
                const float b = high - (high - low) / 3.f;
                vector3 unused;
                if (gapAt(a, unused) < gapAt(b, unused))
                {
                    high = b;
                }
                else
                {
                    low = a;
                }
            }
            const float s = (low + high) * 0.5f;
            const float gap = gapAt(s, normal);
            if (gap >= -1.0e-5f || s < kNear)
            {
                break;
            }
            // Moving the end moves the place that touches by its share of the way.
            to += normal * (-gap / std::max(s, 0.3f));
            pushed = true;
        }
        if (pushed && settings.cheapCollision)
        {
            break;
        }
    }
    return pushed;
}

// The same against the colliders of the scene's physics. from: the near end of the bone, with
// the bone held out as well; null for the point alone. was: where the point was a tick ago.
bool TailAnimator::Impl::pushOutOfWorld(const vector3* from, const vector3& was, vector3& point, float radius) const
{
    // In 2D a collider is felt this far in front of and behind the point.
    constexpr float kDepth = 20.f;
    radius = std::max(radius, 1.0e-3f);
    static thread_local std::vector<CapsuleContact> contacts;
    bool pushed = false;

    // It may have gone right through something thin in one tick.
    const vector3 moved = point - was;
    const float far = moved.length();
    if (far > radius * 0.5f)
    {
        PhysicsHit hit;
        if (physics->raycastStatic(was, moved, far, hit, settings.worldLayers))
        {
            // A one-way platform is solid from above only, as capsuleContacts has it.
            bool passes = hit.oneWay && hit.normal.y < 0.5f;
            for (const Node* above = hit.node; above && !passes; above = above->parent())
            {
                passes = std::find(ignored.begin(), ignored.end(), above) != ignored.end();
            }
            vector3 normal = hit.normal;
            if (settings.collide2D)
            {
                normal.z = 0.f;
                normal = normal.normalized();
            }
            if (!passes && !isZero(normal) && dot(normal, moved) < 0.f)
            {
                // It stays on the side it was, and goes on along the surface.
                const vector3 left = point - hit.point;
                point = hit.point + left - normal * dot(left, normal) + normal * radius;
                pushed = true;
            }
        }
    }

    const auto pushAt = [&](float s, const vector3* line) {
        const vector3 at = from ? *from + (point - *from) * s : point;
        vector3 a = line ? *line : at;
        vector3 b = at;
        if (settings.collide2D)
        {
            a = at - vector3{0.f, 0.f, kDepth};
            b = at + vector3{0.f, 0.f, kDepth};
        }
        physics->capsuleContacts(a, b, radius, contacts, settings.worldLayers, &ignored);
        if (contacts.empty())
        {
            return false;
        }
        vector3 shift{};
        for (const CapsuleContact& contact : contacts)
        {
            vector3 normal = contact.normal;
            float depth = contact.depth;
            if (settings.collide2D)
            {
                normal.z = 0.f;
                const float size = normal.length();
                if (size < 0.2f)
                {
                    continue;
                }
                normal = normal / size;
                depth = depth / size;
            }
            float share = s;
            if (line)
            {
                const vector3 along = point - *line;
                const float size = dot(along, along);
                share = size > kTiny ? clamp01(dot(contact.point - *line, along) / size) : 1.f;
                if (share < 0.15f)
                {
                    continue;
                }
            }
            const float still = depth - dot(shift, normal) * share;
            if (still > 0.f)
            {
                shift += normal * (still / std::max(share, 0.3f));
            }
            if (settings.cheapCollision)
            {
                break;
            }
        }
        if (isZero(shift))
        {
            return false;
        }
        point += shift;
        return true;
    };
    for (int pass = 0; pass < 2; ++pass)
    {
        bool any = false;
        if (from && settings.collide2D)
        {
            any = pushAt(0.35f, nullptr) || any;
            any = pushAt(0.7f, nullptr) || any;
        }
        else if (from)
        {
            any = pushAt(1.f, from) || any;
        }
        any = pushAt(1.f, nullptr) || any;
        if (!any)
        {
            break;
        }
        pushed = true;
    }
    return pushed;
}

// Keeps a point off the points of the other chains of this object, each giving way by half.
// Two that the animation puts closer than their radii are left as close as it puts them.
bool TailAnimator::Impl::pushOutOfChains(std::size_t index, std::size_t at, vector3& point) const
{
    const Chain& own = chains[index];
    bool pushed = false;
    for (std::size_t c = 0; c < chains.size(); ++c)
    {
        const Chain& other = chains[c];
        if (c == index || !other.started)
        {
            continue;
        }
        for (std::size_t q = 1; q < other.live.position.size(); ++q)
        {
            vector3 away = point - other.live.position[q];
            vector3 apart = own.rest[at] - other.rest[q];
            if (settings.collide2D)
            {
                away.z = 0.f;
                apart.z = 0.f;
            }
            const float reach = std::min(own.values[at].radius + other.values[q].radius, apart.length());
            const float distance = away.length();
            if (distance < reach && distance > kTiny)
            {
                point += away * ((reach - distance) * 0.5f / distance);
                pushed = true;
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
// when nobody has written since this object did. And where the chain hangs from.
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
        bone.localScale = bone.node->scale();
    }
    if (chain.base < 0)
    {
        const Node* above = chain.bones[0].node->parent();
        chain.parentMatrix = above ? above->worldMatrix() : Matrix4::identity();
        return;
    }
    chain.linkMatrix = Matrix4::identity();
    for (const Node* link : chain.links)
    {
        chain.linkMatrix = chain.linkMatrix * link->localMatrix();
    }
}

void TailAnimator::Impl::restore(Chain& chain) const
{
    for (Bone& bone : chain.bones)
    {
        if (bone.hasWritten)
        {
            bone.node->setRotation(bone.animated);
            bone.node->setPosition(bone.animatedPosition);
            bone.hasWritten = false;
        }
    }
}

// Whether any of the chains may be in the camera's view.
bool TailAnimator::Impl::inView(const TailFrame& frame) const
{
    for (const Chain& chain : chains)
    {
        const vector3 at = originOf(chain.bones[0].node->worldMatrix());
        const float reach = chain.length * 1.25f + 0.5f;
        Aabb box;
        box.min = at - vector3{reach, reach, reach};
        box.max = at + vector3{reach, reach, reach};
        box.empty = false;
        if (frustumContains(frame.view, box))
        {
            return true;
        }
    }
    return false;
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

// Turns the bones before a point, one after another, so the point comes to a place. before:
// how the animation has each, which is what its limits are measured from.
void TailAnimator::Impl::bendTo(
    Chain& chain, const std::vector<quaternion>& before, std::size_t effector, const vector3& target) const
{
    const std::size_t count = chain.bones.size();
    const float share = settings.ikWeight / (static_cast<float>(count) * 1.3f);
    for (int pass = 0; pass < settings.ikIterations; ++pass)
    {
        for (std::size_t turnIndex = 0; turnIndex < effector; ++turnIndex)
        {
            const std::size_t i = settings.ikInvert ? turnIndex : effector - 1 - turnIndex;
            const float along = count > 1 ? static_cast<float>(i) / static_cast<float>(count - 1) : 0.f;
            Bone& bone = chain.bones[i];
            const float weight = settings.ikWeightCurve.keys.empty()
                                     ? settings.ikWeight - share * static_cast<float>(i)
                                     : clamp01(settings.ikWeight * settings.ikWeightCurve.evaluate(along));
            if (weight <= 0.f)
            {
                continue;
            }
            const vector3 toEnd = chain.rest[effector] - chain.rest[i];
            const vector3 toTarget = target - chain.rest[i];
            quaternion turn = turnBetween(toEnd, toTarget);
            const float far = toEnd.length();
            const float wanted = toTarget.length();
            if (wanted < far && dot(toEnd, toTarget) > 0.f && cross(toEnd, toTarget).length() < 0.02f * far * wanted)
            {
                // The end is past a target that is straight ahead: no turn brings it nearer, so
                // the bone is turned to one side, which folds the chain and lets the others work.
                const vector3 way = toEnd / far;
                vector3 side = chain.bones[0].world.rotate({1.f, 0.f, 0.f});
                side -= way * dot(side, way);
                if (side.lengthSquared() < 1.0e-6f)
                {
                    side = chain.bones[0].world.rotate({0.f, 1.f, 0.f});
                    side -= way * dot(side, way);
                }
                const float fold = std::acos(clampTo(wanted / far, 0.f, 1.f)) * kDegrees;
                turn = quaternion::fromAxisAngle(side.normalized(), std::min(fold, 45.f));
            }
            if (weight < 1.f)
            {
                turn = blend(quaternion::identity(), turn, weight);
            }
            const quaternion above = i == 0 ? chain.parentWorld : chain.bones[i - 1].world;
            quaternion local = (above.conjugated() * (turn * bone.world)).normalized();
            if (settings.ikTwistLimit < 180.f)
            {
                const vector3 axis = chain.span[i + 1].normalized();
                const quaternion apart = (before[i].conjugated() * local).normalized();
                const float twist = turnAbout(apart, axis);
                const float kept = clampTo(twist, -settings.ikTwistLimit, settings.ikTwistLimit);
                if (!isZero(axis) && std::fabs(twist - kept) > 1.0e-3f)
                {
                    local = (before[i] * apart * quaternion::fromAxisAngle(axis, kept - twist)).normalized();
                }
            }
            if (settings.ikAngleLimit < 180.f)
            {
                // The first bones turn least: a tail bends along its length, not at its root.
                const float limit =
                    settings.ikAngleLimit *
                    (settings.ikAngleLimitCurve.keys.empty()
                         ? std::min(1.f, static_cast<float>(i + 1) / static_cast<float>(count) * 3.f)
                         : std::max(settings.ikAngleLimitCurve.evaluate(along), 0.f));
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
}

// Bends the chain for its tip to touch the point reached for.
void TailAnimator::Impl::reach(Chain& chain) const
{
    if (!hasGoal || settings.ikBlend <= 0.f)
    {
        chain.goalStarted = false;
        chain.bentStarted = false;
        return;
    }
    vector3 target = goal;
    if (settings.ikSmoothing > 0.f)
    {
        if (!chain.goalStarted)
        {
            chain.goal = goal;
            chain.goalSpeed = {};
        }
        else if (elapsed > 0.f)
        {
            chain.goal = ease(chain.goal, goal, chain.goalSpeed, settings.ikSmoothing * 0.5f, elapsed);
        }
        target = chain.goal;
    }
    chain.goalStarted = true;
    const std::size_t count = chain.bones.size();
    std::vector<quaternion> before(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        Bone& bone = chain.bones[i];
        before[i] = bone.local;
        if (settings.ikContinuous && chain.bentStarted)
        {
            bone.local = (bone.bent * bone.local).normalized();
        }
    }
    forward(chain);
    bendTo(chain, before, count, target);
    if (settings.ikAlignEnd > 0.f && goalTurns)
    {
        // The last bone turned as the target is, and the others bent again for its end to be
        // where the target is.
        const quaternion wanted = arc(chain.bones[count - 1].world, goalTurn, settings.ikAlignEnd);
        if (count > 1)
        {
            bendTo(chain, before, count - 1, target - wanted.rotate(chain.span[count]));
        }
        const quaternion above = count > 1 ? chain.bones[count - 2].world : chain.parentWorld;
        chain.bones[count - 1].local = (above.conjugated() * wanted).normalized();
        forward(chain);
    }
    if (settings.ikStretch > 0.f)
    {
        const std::vector<vector3> spans = chain.span;
        for (int pass = 0; pass < 3; ++pass)
        {
            // What is left to the target is shared out among the bones by how much each
            // points at it.
            const vector3 left = target - chain.rest[count];
            const float distance = left.length();
            if (distance < 1.0e-4f)
            {
                break;
            }
            const vector3 way = left / distance;
            float whole = 0.f;
            std::vector<float> part(count + 1, 0.f);
            for (std::size_t j = 1; j <= count; ++j)
            {
                const vector3 bone = chain.rest[j] - chain.rest[j - 1];
                const float along = count > 1 ? static_cast<float>(j - 1) / static_cast<float>(count - 1) : 0.f;
                const float toward = std::max(dot(bone.normalized(), way), 0.f);
                part[j] = bone.length() * toward * std::max(settings.ikStretchCurve.evaluate(along), 0.f);
                whole += part[j] * toward;
            }
            if (whole < kTiny)
            {
                break;
            }
            for (std::size_t j = 1; j <= count; ++j)
            {
                const float length = spans[j].length();
                const float now = chain.span[j].length();
                if (length > kTiny)
                {
                    const float longer = std::min(now + distance * part[j] / whole, length * (1.f + settings.ikStretch));
                    chain.span[j] = spans[j] * (std::max(longer, now) / length);
                }
            }
            forward(chain);
        }
        for (std::size_t j = 1; j <= count; ++j)
        {
            chain.span[j] = mix(spans[j], chain.span[j], settings.ikBlend);
        }
    }
    for (std::size_t i = 0; i < count; ++i)
    {
        Bone& bone = chain.bones[i];
        bone.bent = (bone.local * before[i].conjugated()).normalized();
        if (settings.ikBlend < 1.f)
        {
            bone.local = arc(before[i], bone.local, settings.ikBlend);
        }
    }
    chain.bentStarted = true;
}

// This frame's pose before the motion: the animation's, the first bone's swing, the reach.
// Nothing here touches a node.
void TailAnimator::Impl::begin(Chain& chain)
{
    const std::size_t count = chain.bones.size();
    const Matrix4 above =
        chain.base < 0 ? chain.parentMatrix
                       : chains[static_cast<std::size_t>(chain.base)].placed[static_cast<std::size_t>(chain.baseBone)] * chain.linkMatrix;
    chain.parentWorld = rotationOf(above);
    chain.parentOrigin = originOf(above);
    chain.parentScale = worldScaleOf(above);
    chain.mirrored = mirrors(above);
    Matrix4 place = above;
    for (std::size_t i = 0; i < count; ++i)
    {
        Bone& bone = chain.bones[i];
        quaternion held = bone.animated;
        bone.posedPosition = bone.animatedPosition;
        if (settings.ignoreAnimation > 0.f)
        {
            held = arc(bone.animated, bone.bind, settings.ignoreAnimation);
            bone.posedPosition = mix(bone.animatedPosition, bone.bindPosition, settings.ignoreAnimation);
        }
        bone.posed = chain.mirrored ? mirroredTurn(held) : held;
        bone.local = bone.posed;
        place = place * matrixOf(bone.posedPosition, held, bone.localScale);
        bone.scale = worldScaleOf(place);
        if (i == 0)
        {
            chain.anchor = originOf(place);
        }
    }
    for (std::size_t j = 1; j <= count; ++j)
    {
        chain.span[j] = scaled(j < count ? chain.bones[j].posedPosition : chain.tipLocal, chain.bones[j - 1].scale);
    }
    // The lengths at rest are of the size the chain had when they were measured: at another
    // (a character that grows, one found while it had no size) they are measured again.
    const vector3 apart = chain.parentScale - chain.measuredScale;
    if (apart.lengthSquared() > 1.0e-8f * std::max(chain.parentScale.lengthSquared(), 1.0e-8f))
    {
        chain.measuredScale = chain.parentScale;
        chain.length = 0.f;
        for (std::size_t j = 1; j <= count; ++j)
        {
            const vector3 local = j < count ? chain.bones[j].bindPosition : chain.tipLocal;
            chain.restLength[j] = scaled(local, chain.bones[j - 1].scale).length();
            chain.length += chain.restLength[j];
        }
        readValues(chain);
    }

    quaternion offset = quaternion::fromEulerYXZ(settings.rotationOffset);
    if (settings.waving)
    {
        chain.waveTime += elapsed * 2.f * settings.wavingSpeed;
        vector3 swing;
        if (settings.wave == TailWave::Sine)
        {
            float angle = std::sin(chain.waveTime) * 30.f * settings.wavingRange;
            if (settings.wavingCosine)
            {
                chain.waveCosTime += elapsed * 2.535f * settings.wavingSpeed;
                angle += std::cos(chain.waveCosTime) * 27.f * settings.wavingRange;
            }
            swing = settings.wavingAxis * angle;
        }
        else
        {
            const float at = chain.waveTime * 0.23f;
            const float other = settings.wavingAlternate;
            const vector3 noise{
                noise2(at, other * -5.3f), noise2(other * 100.7f + at, at + other * 100.7f), noise2(other * 20.9f, at)};
            swing = scaled(settings.wavingAxis, noise) * (settings.wavingRange * 35.f);
        }
        offset = quaternion::fromEulerYXZ(swing) * offset;
    }
    chain.bones[0].local = (chain.bones[0].local * offset).normalized();

    if (settings.ik)
    {
        reach(chain);
    }
    // What was added to the animation's pose goes with the weight, as the motion does: at
    // none of it the bones are the animation's.
    for (std::size_t i = 0; i < count; ++i)
    {
        const float weight = chain.values[i].weight * fade;
        if (weight < 1.f)
        {
            chain.bones[i].local = arc(chain.bones[i].posed, chain.bones[i].local, weight);
        }
    }
    forward(chain);

    chain.wind = chain.sceneWind;
    if (!isZero(settings.wind))
    {
        const float at = windTime + chain.windPhase;
        const float strength = std::max(1.f + settings.windGusts * noise2(at * 0.6f, 3.7f), 0.f);
        chain.wind += settings.wind * strength;
        if (settings.windTurbulence > 0.f)
        {
            const vector3 gust{noise2(at * 1.3f, 17.1f), noise2(at * 1.7f, 41.3f), noise2(at * 1.1f, 73.9f)};
            chain.wind += gust * (settings.wind.length() * settings.windTurbulence);
        }
    }
    chain.wind *= kForce;
}

// Holds a point to how far from another it may be, for a bone of that length between them.
void TailAnimator::Impl::limitStretch(const vector3& base, vector3& point, float length) const
{
    const vector3 back = base - point;
    const float distance = back.length();
    if (distance <= kTiny)
    {
        return;
    }
    const float stretch = settings.maxStretching;
    const vector3 atLength = point + back * ((distance - length) / distance);
    const float longest = length + length * 2.5f * stretch;
    if (distance > longest)
    {
        if (stretch <= 0.f)
        {
            point = atLength;
            return;
        }
        // The less it may stretch, the harder it is brought back.
        float share = clampTo(1.f - longest / distance + mix(0.4f, 0.f, stretch), 0.f, 0.99f);
        if (settings.reactionSpeed < 0.5f)
        {
            share *= kSoft * (10.f + settings.reactionSpeed * 30.f);
        }
        point = mix(point, base - back * (longest / distance), share);
        return;
    }
    const float loose = length + length * 1.1f * stretch;
    if (distance < loose)
    {
        if (stretch <= 0.f)
        {
            point = atLength;
            return;
        }
        const float share = clamp01(1.f - distance / loose + mix(0.4f, 0.f, stretch) * 1.5f);
        point = mix(point, atLength, share);
    }
}

// Holds a bone to how far it may turn from where the animation points it. It keeps the
// length it has.
void TailAnimator::Impl::limitAngle(const Chain& chain, State& state, std::size_t at) const
{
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
    float limit = settings.angleLimit;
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
        float least = -limit;
        float most = limit;
        if (settings.angleLimitRange.x != settings.angleLimitRange.y)
        {
            least = settings.angleLimitRange.x;
            most = settings.angleLimitRange.y;
            limit = std::max(std::fabs(least), std::fabs(most));
        }
        const vector3 axis = settings.angleLimitAxis.normalized();
        const quaternion turn = (bone.world.conjugated() * turnFromTo(from, to) * bone.world).normalized();
        const float angle = turnAbout(turn, axis);
        const float kept = clampTo(angle, least, most);
        over = std::fabs(angle - kept);
        if (over < 1.0e-4f)
        {
            return;
        }
        const quaternion bounded = (turn * quaternion::fromAxisAngle(axis, kept - angle)).normalized();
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

// Takes a point out of everything it is held out of, and notes the touch.
void TailAnimator::Impl::collide(std::size_t index, State& state, std::size_t at, const vector3& was) const
{
    const Chain& chain = chains[index];
    const Values& values = chain.values[at];
    const bool edge = settings.collisionShape == TailCollisionShape::Chain && at > 0;
    const vector3 before = state.position[at];
    vector3& point = state.position[at];
    bool pushed = false;
    if (!shapes.empty())
    {
        pushed = pushOut(point, values.radius);
        if (edge)
        {
            pushed = pushEdgeOut(state.position[at - 1], chain.values[at - 1].radius, point, values.radius) || pushed;
        }
    }
    if (physics)
    {
        pushed = pushOutOfWorld(edge ? &state.position[at - 1] : nullptr, was, point, values.radius) || pushed;
    }
    if (settings.collideChains && at > 0)
    {
        pushed = pushOutOfChains(index, at, point) || pushed;
    }
    if (!pushed)
    {
        return;
    }
    if (values.damping > 0.f)
    {
        // What it was pushed is not speed it had.
        state.previous[at] += (point - before) * values.damping;
    }
    state.contact[at] = 1;
    // A point that touched a collider counts as touching for a few ticks, and the two after
    // it for fewer.
    state.contactTime[at] = tick * 7.f;
    if (at + 1 < state.contactTime.size())
    {
        state.contactTime[at + 1] = std::max(state.contactTime[at + 1], tick * 3.5f);
    }
    if (at + 2 < state.contactTime.size())
    {
        state.contactTime[at + 2] = std::max(state.contactTime[at + 2], tick * 3.f);
    }
}

// One tick of one chain's points.
void TailAnimator::Impl::step(
    std::size_t index, State& state, const vector3& anchor, const vector3& carried, const vector3& kick, bool deflect) const
{
    const Chain& chain = chains[index];
    const std::size_t count = chain.bones.size();
    // Where the animation puts the points is known for this frame's first bone; this tick's
    // may be part of the way there.
    const vector3 slide = anchor - chain.anchor;
    const bool collides = !shapes.empty() || physics != nullptr || settings.collideChains;
    const bool loose = settings.firstBone == TailFirstBone::Free;
    // The first point that moves by itself.
    const std::size_t first = loose ? 0 : (settings.firstBone == TailFirstBone::Anchor ? 2 : 1);
    if (!loose)
    {
        state.previous[0] = state.position[0];
        state.position[0] = anchor;
    }
    if (first == 2)
    {
        state.previous[1] = state.position[1];
        state.position[1] = chain.rest[1] + slide;
        state.push[1] = state.position[1] - state.previous[1];
        state.contact[1] = 0;
    }
    state.referenceBefore[0] = state.reference[0];
    state.reference[0] = chain.bones[0].world;

    // Each point goes on the way it was going.
    for (std::size_t at = first; at <= count; ++at)
    {
        const Values& values = chain.values[at];
        state.position[at] += carried;
        state.previous[at] += carried;
        if (at == std::max<std::size_t>(first, 1))
        {
            state.previous[at] += kick;
        }
        const vector3 push = state.position[at] - state.previous[at];
        state.previous[at] = state.position[at];
        const float keep = values.keep * (state.contact[at] ? values.slippery : 1.f);
        state.position[at] += push * keep;
        state.push[at] = push;
    }

    for (std::size_t at = first; at <= count; ++at)
    {
        const Values& values = chain.values[at];
        // Where it was at the end of the last tick, for what it may have gone through.
        const vector3 was = state.previous[at];
        const float felt = state.contactTime[at] > 0.f ? 1.f : 0.f;
        const float response = values.damping > 0.f ? 1.f - std::exp(-tick * 20.f / values.damping) : 1.f;
        state.touch[at] += (felt - state.touch[at]) * response;
        // Let go of a collider it comes back slowly, the more the damping.
        const float pull = values.pull * (state.contact[at] ? 1.f : 1.f - 0.8f * values.damping * state.touch[at]);
        const vector3 force = values.gravity + chain.wind;

        if (at == 0)
        {
            // The first bone's own origin: pulled to where the animation has it, at the
            // distance it has from its parent, or, right on its parent, within reach of it.
            const vector3 base = chain.parentOrigin + slide;
            const float hold = (chain.anchor - chain.parentOrigin).length();
            const float reach = hold > 1.0e-4f ? hold : chain.restLength[1];
            vector3 target = anchor;
            if (!isZero(force))
            {
                vector3 lean = force * (reach / std::max(values.pull, 1.0e-4f));
                const float size = lean.length();
                lean = size > reach ? lean * (reach / size) : lean;
                target += lean;
            }
            state.position[0] += (target - state.position[0]) * pull;
            if (values.reaction < 1.f)
            {
                state.position[0] = smoothPoint(state.previous[0], state.position[0], state.velocity[0], values.reaction);
            }
            const bool touching = state.contact[0] != 0;
            state.contact[0] = 0;
            if (!touching && state.contactTime[0] > 0.f)
            {
                state.contactTime[0] -= tick;
            }
            if (collides)
            {
                collide(index, state, 0, was);
            }
            if (settings.maxStretching < 1.f)
            {
                if (hold > 1.0e-4f)
                {
                    limitStretch(base, state.position[0], hold);
                }
                else
                {
                    const vector3 off = state.position[0] - anchor;
                    const float most = reach * settings.maxStretching;
                    const float far = off.length();
                    state.position[0] = far > most ? anchor + off * (most / far) : state.position[0];
                }
            }
            continue;
        }

        const std::size_t b = at - 1;
        const Bone& bone = chain.bones[b];
        const vector3 span = chain.span[at] * values.length;
        const float length = span.length();

        // Where the bone before puts it: by how the animation turns that bone, or by how the
        // bone before that one was turned at the last tick, which is what sends a turn down
        // the chain a bone a tick.
        const float follow = collides ? mix(values.slithery, values.reflect, state.touch[at]) : values.slithery;
        quaternion turn = values.curls ? bone.world * values.stiffCurl : bone.world;
        if (follow > 0.f)
        {
            quaternion lead = b == 0 ? chain.parentWorld : state.reference[b - 1];
            if (b > 0 && values.slithery > 1.f)
            {
                lead = blend(lead, state.referenceBefore[b - 1], (values.slithery - 1.f) * 5.f);
            }
            quaternion trailing = (values.curls ? lead * values.curl * bone.local : lead * bone.local).normalized();
            if (settings.tangle != 0.f)
            {
                // Each bone makes more of the turn it is given, or less.
                trailing = scaleTurn(bone.world, trailing, 1.f + settings.tangle * (settings.tangle > 0.f ? 0.35f : 0.5f));
            }
            turn = follow >= 1.f ? trailing : blend(turn, trailing, follow);
        }
        vector3 target = state.position[b] + turn.rotate(span);

        // Gravity and wind turn it about the point before, so a steady push gives a steady pose.
        if (!isZero(force))
        {
            const vector3 out = target - state.position[b];
            const vector3 bent = out + force * (length / std::max(values.pull, 1.0e-4f));
            const float size = bent.length();
            if (size > kTiny)
            {
                target = state.position[b] + bent * (out.length() / size);
            }
        }

        state.position[at] += (target - state.position[at]) * pull;
        if (values.reaction < 1.f)
        {
            state.position[at] = smoothPoint(state.previous[at], state.position[at], state.velocity[at], values.reaction);
        }

        const bool touching = state.contact[at] != 0;
        state.contact[at] = 0;
        if (!touching && state.contactTime[at] > 0.f)
        {
            state.contactTime[at] -= tick;
        }
        if (collides)
        {
            collide(index, state, at, was);
        }

        if (settings.maxStretching < 1.f)
        {
            limitStretch(state.position[b], state.position[at], length);
        }
        if (settings.axis2D > 0)
        {
            const vector3 axis = bone.world.rotate(
                settings.axis2D == 1 ? vector3{1.f, 0.f, 0.f}
                                     : (settings.axis2D == 2 ? vector3{0.f, 1.f, 0.f} : vector3{0.f, 0.f, 1.f}));
            state.position[at] -= axis * dot(state.position[at] - state.position[b], axis);
        }
        if (settings.angleLimit < 180.f ||
            (!isZero(settings.angleLimitAxis) && settings.angleLimitRange.x != settings.angleLimitRange.y))
        {
            limitAngle(chain, state, at);
        }
        // Holding the bone to its length and its angle may have put the point back in a
        // collider: out again, which is what shows when the two cannot both be had.
        if (collides)
        {
            collide(index, state, at, was);
        }

        if (deflect && at < count)
        {
            // Each bone before a bend is laid toward the point past the bend.
            float strongest = 0.f;
            std::size_t before = 0;
            for (std::size_t source = 1; source < count; ++source)
            {
                if (chain.bendHold[source] <= 0)
                {
                    continue;
                }
                if (source <= at)
                {
                    before = source;
                    continue;
                }
                if (chain.bend[source] < strongest)
                {
                    continue;
                }
                strongest = chain.bend[source];
                const float along = static_cast<float>(at - before) / static_cast<float>(source - before);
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
    const auto placed = [&](std::size_t at) {
        const float weight = chain.values[at].weight;
        return weight >= 1.f ? state.position[at] : mix(chain.rest[at] + slide, state.position[at], weight);
    };
    vector3 from = placed(0);
    for (std::size_t i = 0; i < count; ++i)
    {
        const Values& values = chain.values[i + 1];
        const vector3 to = placed(i + 1);
        const quaternion turned = (turnBetween(inherited.rotate(chain.span[i + 1]), to - from) * inherited).normalized();
        state.referenceBefore[i] = state.reference[i];
        state.reference[i] =
            values.rotation < 1.f ? smoothTurn(state.reference[i], turned, state.turning[i], values.rotation) : turned;
        if (settings.rollLag > 0.f)
        {
            // The roll it is to have is the one the bone before has now, carried on along the
            // chain; its own last one goes part of the way there.
            const vector3 way = (to - from).normalized();
            const vector3 span = chain.span[i + 1];
            quaternion lead = i == 0 ? turned : (state.rolled[i - 1] * chain.bones[i].local).normalized();
            lead = (turnBetween(lead.rotate(span), way) * lead).normalized();
            quaternion own = state.rolled[i];
            own = (turnBetween(own.rotate(span), way) * own).normalized();
            // The first bone rolls with the animation; each one after it, late.
            state.rolled[i] = i == 0 ? lead : blend(own, lead, mix(1.f, 0.04f, settings.rollLag));
            state.rollBefore[i] = state.roll[i];
            state.roll[i] = turnAbout((state.rolled[i] * turned.conjugated()).normalized(), way);
        }
        else
        {
            state.rolled[i] = turned;
            state.roll[i] = 0.f;
            state.rollBefore[i] = 0.f;
        }
        if (i + 1 < count)
        {
            inherited = (turned * chain.bones[i + 1].local).normalized();
        }
        from = to;
    }
}

// One tick of a chain, with its first bone at anchor.
void TailAnimator::Impl::run(std::size_t index, const vector3& anchor)
{
    Chain& chain = chains[index];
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
    const bool deflect =
        settings.deflection > 0.f && (!shapes.empty() || physics != nullptr || !settings.deflectOnlyCollisions);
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
        step(index, chain.plain, anchor, carried, kick, false);
        findBends(chain);
    }
    else
    {
        chain.plainStarted = false;
    }
    step(index, chain.live, anchor, carried, kick, deflect);
    chain.offsetBefore = chain.offsetNow;
    for (std::size_t j = 0; j <= count; ++j)
    {
        chain.offsetNow[j] = chain.live.position[j] - anchor;
    }
}

// How the bones are turned and moved onto the points, between the last two ticks.
void TailAnimator::Impl::write(Chain& chain) const
{
    const std::size_t count = chain.bones.size();
    // Between two ticks the points are shown part of the way from the last tick to this one.
    const float between = clamp01(clock / tick);
    for (std::size_t j = 0; j <= count; ++j)
    {
        const vector3 moved = chain.anchor + mix(chain.offsetBefore[j], chain.offsetNow[j], between);
        const float weight = clamp01(chain.values[j].weight * fade);
        chain.shown[j] = weight >= 1.f ? moved : mix(chain.rest[j], moved, weight);
    }
    const bool loose = settings.firstBone == TailFirstBone::Free && !settings.rotationOnly;
    if (!loose)
    {
        chain.shown[0] = chain.rest[0];
    }
    if (settings.rotationOnly)
    {
        // Each bone points at its point from where the bones before leave it.
        for (std::size_t j = 1; j <= count; ++j)
        {
            const vector3 way = (chain.shown[j] - chain.shown[j - 1]).normalized();
            chain.shown[j] = isZero(way) ? chain.shown[j - 1] + chain.bones[j - 1].world.rotate(chain.span[j])
                                         : chain.shown[j - 1] + way * chain.span[j].length();
        }
    }
    quaternion inherited = chain.bones[0].world;
    quaternion above = chain.parentWorld;
    for (std::size_t i = 0; i < count; ++i)
    {
        Bone& bone = chain.bones[i];
        const vector3 way = chain.shown[i + 1] - chain.shown[i];
        const quaternion turned = (turnBetween(inherited.rotate(chain.span[i + 1]), way) * inherited).normalized();
        quaternion shown = turned;
        if (settings.rollLag > 0.f && !isZero(way))
        {
            float apart = chain.live.roll[i] - chain.live.rollBefore[i];
            apart = apart > 180.f ? apart - 360.f : (apart < -180.f ? apart + 360.f : apart);
            const float roll = (chain.live.rollBefore[i] + apart * between) * clamp01(chain.values[i].weight * fade);
            shown = (quaternion::fromAxisAngle(way.normalized(), roll) * turned).normalized();
        }
        bone.out = (above.conjugated() * shown).normalized();
        bone.out = chain.mirrored ? mirroredTurn(bone.out) : bone.out;
        bone.outPosition = bone.posedPosition;
        if (i > 0 && !settings.rotationOnly)
        {
            // Moved as well: a bone may be longer or shorter than the animation has it.
            bone.outPosition = unscaled(above.conjugated().rotate(chain.shown[i] - chain.shown[i - 1]), chain.bones[i - 1].scale);
        }
        else if (i == 0 && loose)
        {
            bone.outPosition = unscaled(above.conjugated().rotate(chain.shown[0] - chain.parentOrigin), chain.parentScale);
        }
        above = shown;
        if (i + 1 < count)
        {
            inherited = (turned * chain.bones[i + 1].local).normalized();
        }
    }
    if (chain.carries)
    {
        Matrix4 place = chain.base < 0 ? chain.parentMatrix
                                       : chains[static_cast<std::size_t>(chain.base)].placed[static_cast<std::size_t>(chain.baseBone)] *
                                             chain.linkMatrix;
        chain.placed.resize(count);
        for (std::size_t i = 0; i < count; ++i)
        {
            const Bone& bone = chain.bones[i];
            place = place * matrixOf(bone.outPosition, bone.out, bone.localScale);
            chain.placed[i] = place;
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
    // The bones' ends and the nodes the settings name are found when the bones are.
    const TailAnimatorSettings& now = m.settings;
    const bool again = !samePosition(settings.endOffset, now.endOffset) || settings.ikTarget != now.ikTarget ||
                       settings.wavingCycle != now.wavingCycle || settings.distanceFrom != now.distanceFrom ||
                       settings.collideWorld != now.collideWorld || settings.worldIgnore != now.worldIgnore;
    TailAnimatorSettings s = settings;
    s.slithery = clampTo(s.slithery, 0.f, 1.2f);
    s.curling = clamp01(s.curling);
    s.springiness = clamp01(s.springiness);
    s.reactionSpeed = clamp01(s.reactionSpeed);
    s.rotationRelevancy = clamp01(s.rotationRelevancy);
    s.sustain = clamp01(s.sustain);
    s.unifyBendiness = clamp01(s.unifyBendiness);
    s.tangle = clampTo(s.tangle, -1.f, 1.f);
    s.rollLag = clamp01(s.rollLag);
    s.weight = clamp01(s.weight);
    s.ignoreAnimation = clamp01(s.ignoreAnimation);
    s.maxStretching = clamp01(s.maxStretching);
    s.angleLimit = clampTo(s.angleLimit, 1.f, 181.f);
    s.angleLimitRange.x = clampTo(s.angleLimitRange.x, -180.f, 180.f);
    s.angleLimitRange.y = clampTo(s.angleLimitRange.y, -180.f, 180.f);
    if (s.angleLimitRange.x > s.angleLimitRange.y)
    {
        std::swap(s.angleLimitRange.x, s.angleLimitRange.y);
    }
    s.limitSmoothing = clamp01(s.limitSmoothing);
    s.motionInfluence = clampTo(s.motionInfluence, 0.f, 1.5f);
    s.motionInfluenceY = clamp01(s.motionInfluenceY);
    s.axis2D = s.axis2D < 0 ? 0 : (s.axis2D > 3 ? 3 : s.axis2D);
    s.lengthMultiplier = std::max(s.lengthMultiplier, 0.f);
    s.wavingSpeed = std::max(s.wavingSpeed, 0.f);
    s.windGusts = clamp01(s.windGusts);
    s.windTurbulence = std::max(s.windTurbulence, 0.f);
    s.windSpeed = std::max(s.windSpeed, 0.f);
    s.windInfluence = std::max(s.windInfluence, 0.f);
    s.radius = std::max(s.radius, 0.f);
    s.radiusFromLength = std::max(s.radiusFromLength, 0.f);
    s.slippery = clamp01(s.slippery);
    s.reflect = clamp01(s.reflect);
    s.collisionDamping = clamp01(s.collisionDamping);
    s.deflection = clamp01(s.deflection);
    s.deflectionAngle = clampTo(s.deflectionAngle, 1.f, 89.f);
    s.deflectionSmooth = clamp01(s.deflectionSmooth);
    s.ikBlend = clamp01(s.ikBlend);
    s.ikIterations = s.ikIterations < 1 ? 1 : (s.ikIterations > 32 ? 32 : s.ikIterations);
    s.ikWeight = clamp01(s.ikWeight);
    s.ikAngleLimit = clampTo(s.ikAngleLimit, 0.f, 181.f);
    s.ikTwistLimit = clampTo(s.ikTwistLimit, 0.f, 181.f);
    s.ikSmoothing = std::max(s.ikSmoothing, 0.f);
    s.ikStretch = std::max(s.ikStretch, 0.f);
    s.ikAlignEnd = clamp01(s.ikAlignEnd);
    s.timeScale = std::max(s.timeScale, 0.f);
    s.updateRate = clampTo(s.updateRate, 10.f, 240.f);
    s.maxTicks = s.maxTicks < 1 ? 1 : (s.maxTicks > 16 ? 16 : s.maxTicks);
    s.maxDistance = std::max(s.maxDistance, 0.f);
    s.distanceMargin = clamp01(s.distanceMargin);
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

void TailAnimator::setFaded(bool faded)
{
    m_impl->fadedOut = faded;
}

bool TailAnimator::faded() const
{
    return m_impl->fadedOut;
}

void TailAnimator::resetSimulation()
{
    for (Impl::Chain& chain : m_impl->chains)
    {
        chain.started = false;
        chain.inherits = 0;
    }
}

void TailAnimator::rest()
{
    Impl& m = *m_impl;
    if (node())
    {
        // The nodes kept may be gone: they are found again first.
        refresh();
        for (Impl::Chain& chain : m.chains)
        {
            m.restore(chain);
            chain.started = false;
            chain.inherits = 0;
            chain.goalStarted = false;
            chain.bentStarted = false;
        }
    }
    if (m.handed)
    {
        Animator::dropBonePoses(this);
        m.handed = false;
    }
    m.working = false;
    m.idle = true;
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
            if (chain.started && chain.bones[i].name == name)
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

void TailAnimator::movedNodes(std::vector<const Node*>& out) const
{
    for (const Impl::Chain& chain : m_impl->chains)
    {
        for (const Impl::Bone& bone : chain.bones)
        {
            out.push_back(bone.node);
        }
    }
}

void TailAnimator::watchedNodes(std::vector<const Node*>& out) const
{
    for (const Impl::Chain& chain : m_impl->chains)
    {
        out.push_back(chain.bones[0].node);
    }
    for (const Impl::Shape& shape : m_impl->shapes)
    {
        out.push_back(shape.node);
    }
    if (m_impl->reachNode)
    {
        out.push_back(m_impl->reachNode);
    }
}

bool TailAnimator::refresh()
{
    Impl& m = *m_impl;
    Node* own = node();
    if (!own)
    {
        return false;
    }
    Scene* scene = own->scene();
    const std::uint64_t version = scene ? scene->structureVersion() : 0;
    if (m.bound && m.boundScene == scene && m.boundVersion == version)
    {
        return false;
    }
    // The nodes kept may be gone: found again by name. While they are known to be there,
    // what this object wrote on them is taken back first, so the pose found is the animation's.
    if (m.boundScene == scene && m.boundVersion == version)
    {
        for (Impl::Chain& chain : m.chains)
        {
            m.restore(chain);
        }
    }
    m.bind(*this);
    m.boundScene = scene;
    m.boundVersion = version;
    return true;
}

bool TailAnimator::prepare(float dt, const TailFrame& frame)
{
    Impl& m = *m_impl;
    m.working = false;
    if (!node())
    {
        return false;
    }
    refresh();
    if (m.chains.empty())
    {
        return false;
    }
    dt = std::max(dt, 0.f);

    // Far away it fades to the animation and stops.
    if (m.settings.maxDistance > 0.f && (m.distanceNode || frame.hasCamera))
    {
        vector3 away = (m.distanceNode ? originOf(m.distanceNode->worldMatrix()) : frame.eye) -
                       originOf(m.chains.front().bones.front().node->worldMatrix());
        if (m.settings.distanceFlat)
        {
            away.y = 0.f;
        }
        const float most = m.settings.maxDistance * (m.tooFar ? 1.f : 1.f + m.settings.distanceMargin);
        m.tooFar = away.length() > most;
    }
    else
    {
        m.tooFar = false;
    }
    const float wanted = m.fadedOut || m.tooFar ? 0.f : 1.f;
    if (m.settings.fadeTime > 1.0e-4f)
    {
        const float pace = dt / m.settings.fadeTime;
        m.fade = wanted > m.fade ? std::min(m.fade + pace, wanted) : std::max(m.fade - pace, wanted);
    }
    else
    {
        m.fade = wanted;
    }
    if (m.settings.weight * m.fade <= 0.f)
    {
        if (!m.idle)
        {
            for (Impl::Chain& chain : m.chains)
            {
                m.capture(chain);
                m.restore(chain);
                chain.started = false;
                chain.inherits = 0;
                chain.goalStarted = false;
                chain.bentStarted = false;
            }
            if (m.animator && m.handed)
            {
                m.animator->setBonePoses(this, {});
                m.handed = false;
            }
            m.idle = true;
        }
        return false;
    }
    m.idle = false;
    if (m.settings.onlyWhenVisible && frame.hasCamera && !m.inView(frame))
    {
        m.hidden = true;
        return false;
    }
    m.resumed = m.hidden;
    m.hidden = false;

    m.elapsed = dt * m.settings.timeScale;
    m.tick = 1.f / m.settings.updateRate;
    m.clockBefore = m.clock;
    m.clock += m.elapsed;
    m.ticks = 0;
    while (m.clock >= m.tick && m.ticks < m.settings.maxTicks)
    {
        m.clock -= m.tick;
        ++m.ticks;
    }
    if (m.clock >= m.tick)
    {
        // A long frame: the rest is dropped, not run later.
        m.clock = std::fmod(m.clock, m.tick);
    }
    m.windTime += m.elapsed * m.settings.windSpeed;
    m.placeShapes();
    m.physics = m.settings.collideWorld ? frame.physics : nullptr;
    m.hasGoal = m.settings.ik && (m.hasReachPoint || m.reachNode);
    m.goalTurns = m.hasGoal && !m.hasReachPoint;
    if (m.hasGoal)
    {
        m.goal = m.hasReachPoint ? m.reachPoint : originOf(m.reachNode->worldMatrix());
        m.goalTurn = m.goalTurns ? worldRotation(*m.reachNode) : quaternion::identity();
    }
    for (Impl::Chain& chain : m.chains)
    {
        m.capture(chain);
        chain.sceneWind = {};
        if (m.settings.windInfluence > 0.f && frame.scene)
        {
            chain.sceneWind =
                frame.scene->windAt(originOf(chain.bones[0].node->worldMatrix())) * m.settings.windInfluence;
        }
    }
    m.working = true;
    return true;
}

void TailAnimator::simulate()
{
    Impl& m = *m_impl;
    if (!m.working)
    {
        return;
    }
    // Chains that hang from others come after them, level by level; the ones of a level run
    // tick by tick together, for the ones that touch.
    for (std::size_t first = 0; first < m.order.size();)
    {
        std::size_t end = first;
        while (end < m.order.size() && m.chains[m.order[end]].level == m.chains[m.order[first]].level)
        {
            ++end;
        }
        for (std::size_t i = first; i < end; ++i)
        {
            Impl::Chain& chain = m.chains[m.order[i]];
            if (m.valuesStale || chain.values.size() != chain.bones.size() + 1)
            {
                m.readValues(chain);
            }
            m.begin(chain);
            if (chain.started)
            {
                continue;
            }
            chain.live.start(chain.rest, chain.bones);
            chain.plainStarted = false;
            if (chain.inherits > 0)
            {
                chain.live.inherit(chain.before, chain.inherits);
                chain.before = {};
            }
            else
            {
                chain.anchorBefore = chain.anchor;
                chain.anchorTick = chain.anchor;
            }
            for (std::size_t j = 0; j < chain.rest.size(); ++j)
            {
                chain.offsetNow[j] = chain.live.position[j] - chain.anchorTick;
            }
            chain.offsetBefore = chain.offsetNow;
            chain.started = true;
            if (m.settings.prewarm && chain.inherits == 0)
            {
                const int settle = 60 + static_cast<int>(chain.bones.size()) / 2;
                for (int tick = 0; tick < settle; ++tick)
                {
                    m.run(m.order[i], chain.anchor);
                }
                chain.offsetBefore = chain.offsetNow;
            }
            chain.inherits = 0;
        }
        for (std::size_t i = first; i < end; ++i)
        {
            Impl::Chain& chain = m.chains[m.order[i]];
            const vector3 jump = chain.anchor - chain.anchorBefore;
            if (jump.lengthSquared() > kJump * kJump || m.resumed)
            {
                chain.live.shift(jump);
                if (chain.plainStarted)
                {
                    chain.plain.shift(jump);
                }
                chain.anchorTick += jump;
                chain.anchorBefore = chain.anchor;
            }
        }
        for (int tick = 1; tick <= m.ticks; ++tick)
        {
            // Where the first bone was when this tick fell, between the last frame and this one.
            const float share =
                m.elapsed > 0.f ? clamp01((static_cast<float>(tick) * m.tick - m.clockBefore) / m.elapsed) : 1.f;
            for (std::size_t i = first; i < end; ++i)
            {
                const Impl::Chain& chain = m.chains[m.order[i]];
                m.run(m.order[i], mix(chain.anchorBefore, chain.anchor, share));
            }
        }
        for (std::size_t i = first; i < end; ++i)
        {
            Impl::Chain& chain = m.chains[m.order[i]];
            chain.anchorBefore = chain.anchor;
            m.write(chain);
        }
        first = end;
    }
    m.valuesStale = false;
}

void TailAnimator::apply()
{
    Impl& m = *m_impl;
    if (!m.working)
    {
        return;
    }
    m.working = false;
    m.physics = nullptr;
    // With nothing but the skin to show it, there has to be one.
    const bool nodes = !m.settings.skinOnly || !m.animator;
    const bool moves = !m.settings.rotationOnly || m.settings.ignoreAnimation > 0.f;
    m.poses.clear();
    for (const std::size_t index : m.order)
    {
        Impl::Chain& chain = m.chains[index];
        if (!nodes)
        {
            m.restore(chain);
        }
        for (std::size_t i = 0; i < chain.bones.size(); ++i)
        {
            Impl::Bone& bone = chain.bones[i];
            if (nodes)
            {
                bone.node->setRotation(bone.out);
                bone.node->setPosition(bone.outPosition);
                // Read back: the node may store them another way than they were given.
                bone.written = bone.node->rotation();
                bone.writtenPosition = bone.node->position();
                bone.hasWritten = true;
            }
            BonePose pose;
            pose.bone = bone.node->name();
            pose.rotation = bone.out;
            pose.position = bone.outPosition;
            pose.hasPosition = i > 0 ? moves
                                     : (m.settings.firstBone == TailFirstBone::Free && !m.settings.rotationOnly) ||
                                           m.settings.ignoreAnimation > 0.f;
            m.poses.push_back(std::move(pose));
        }
    }
    if (m.animator)
    {
        // The skin is posed from the clip, not from the nodes: the Animator is told.
        m.animator->setBonePoses(this, m.poses);
        m.handed = !m.poses.empty();
    }
}

void TailAnimator::update(float dt)
{
    const Node* own = node();
    TailFrame frame;
    if (Scene* scene = own ? own->scene() : nullptr)
    {
        frame = scene->tailFrame();
    }
    if (prepare(dt, frame))
    {
        simulate();
        apply();
    }
}

} // namespace mh
