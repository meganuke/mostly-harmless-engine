#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <string>

#include <nlohmann/json.hpp>

namespace mh
{

struct WindSettings
{
    // The push at its mean, in the units of a TailAnimator's gravity: 1 leans a slack tail a
    // little, 10 carries it flat.
    float strength = 1.f;
    // How far the wind turns away from where the node points, to each side, in degrees, and
    // how fast it wanders. It tilts up and down a sixth of that.
    float wander = 45.f;
    float wanderSpeed = 0.25f;
    // How much the strength comes and goes: 0 steady, 1 from none to twice.
    float gusts = 0.5f;
    float gustSpeed = 1.f;
    // A push that keeps changing its way, as a share of the strength.
    float turbulence = 0.3f;
    float turbulenceSpeed = 1.f;
    // How much the strength differs from place to place, 0 to 1, and how far apart two places
    // are, in metres, that have a wind of their own: gusts that cross a field.
    float variation = 0.3f;
    float variationSize = 10.f;
    // Over 0: it blows inside a ball of this radius round the node, in metres, less toward its
    // edge. 0: everywhere.
    float radius = 0.f;
};

// The settings as a scene file has them, one key a setting. Reading takes the keys that are
// there; it returns the first whose value is not a number, or "".
MH_API std::string readWindSettings(const nlohmann::json& json, WindSettings& settings);
MH_API nlohmann::json writeWindSettings(const WindSettings& settings);

// The wind of a scene: it blows the way its node points (-Z), wandering round it, and the
// TailAnimators take as much of it as their windInfluence says. Several add up. It draws
// nothing and moves nothing by itself; Scene::windAt gives it to anything else.
class MH_API Wind : public NodeObject
{
public:
    Wind();

    // Values out of range are brought into it.
    void setSettings(const WindSettings& settings);
    const WindSettings& settings() const { return m_settings; }

    // Scene::update, while the scene runs.
    void update(float dt);
    // The push at a place of the world now.
    vector3 at(const vector3& position) const;

private:
    WindSettings m_settings;
    float m_wanderTime = 0.f;
    float m_gustTime = 0.f;
    float m_turbulenceTime = 0.f;
    // The way it blows and its strength, with this moment's wander, gust and turbulence.
    mutable vector3 m_push{};
    mutable vector3 m_center{};
    mutable bool m_ready = false;

    void work() const;
};

} // namespace mh
