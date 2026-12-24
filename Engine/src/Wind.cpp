#include "MostlyHarmless/Wind.h"

#include "TailMath.h"

namespace mh
{

namespace
{

using namespace tail;

template <typename Settings, typename Visitor>
void eachWindSetting(Settings& s, Visitor&& visit)
{
    visit("strength", s.strength);
    visit("wander", s.wander);
    visit("wanderSpeed", s.wanderSpeed);
    visit("gusts", s.gusts);
    visit("gustSpeed", s.gustSpeed);
    visit("turbulence", s.turbulence);
    visit("turbulenceSpeed", s.turbulenceSpeed);
    visit("variation", s.variation);
    visit("variationSize", s.variationSize);
    visit("radius", s.radius);
}

} // namespace

std::string readWindSettings(const nlohmann::json& json, WindSettings& settings)
{
    if (!json.is_object())
    {
        return "settings";
    }
    std::string bad;
    eachWindSetting(settings, [&](const char* key, float& out) {
        const auto found = json.find(key);
        if (found == json.end())
        {
            return;
        }
        if (found->is_number())
        {
            out = found->template get<float>();
        }
        else if (bad.empty())
        {
            bad = key;
        }
    });
    return bad;
}

nlohmann::json writeWindSettings(const WindSettings& settings)
{
    nlohmann::json json = nlohmann::json::object();
    eachWindSetting(settings, [&](const char* key, const float& value) {
        if (std::fabs(value - std::round(value)) < 1.0e-5f)
        {
            json[key] = static_cast<int>(std::lround(value));
        }
        else
        {
            json[key] = value;
        }
    });
    return json;
}

Wind::Wind() : NodeObject(NodeObjectKind::Wind) {}

void Wind::setSettings(const WindSettings& settings)
{
    m_settings = settings;
    WindSettings& s = m_settings;
    s.strength = std::max(s.strength, 0.f);
    s.wander = clampTo(s.wander, 0.f, 180.f);
    s.wanderSpeed = std::max(s.wanderSpeed, 0.f);
    s.gusts = clamp01(s.gusts);
    s.gustSpeed = std::max(s.gustSpeed, 0.f);
    s.turbulence = std::max(s.turbulence, 0.f);
    s.turbulenceSpeed = std::max(s.turbulenceSpeed, 0.f);
    s.variation = clamp01(s.variation);
    s.variationSize = std::max(s.variationSize, 0.01f);
    s.radius = std::max(s.radius, 0.f);
    m_ready = false;
}

void Wind::update(float dt)
{
    dt = std::max(dt, 0.f);
    m_wanderTime += dt * m_settings.wanderSpeed;
    m_gustTime += dt * m_settings.gustSpeed;
    m_turbulenceTime += dt * m_settings.turbulenceSpeed;
    work();
}

void Wind::work() const
{
    const Node* own = node();
    const Matrix4 world = own ? own->worldMatrix() : Matrix4::identity();
    m_center = originOf(world);
    const float yaw = noise2(m_wanderTime, 11.3f) * m_settings.wander;
    const float pitch = noise2(m_wanderTime * 0.8f, 57.9f) * m_settings.wander / 6.f;
    const quaternion turn = quaternion::fromAxisAngle({0.f, 1.f, 0.f}, yaw) * rotationOf(world) *
                            quaternion::fromAxisAngle({1.f, 0.f, 0.f}, pitch);
    const float strength =
        m_settings.strength * std::max(1.f + m_settings.gusts * noise2(m_gustTime * 0.6f, 3.7f), 0.f);
    m_push = turn.rotate({0.f, 0.f, -1.f}) * strength;
    if (m_settings.turbulence > 0.f)
    {
        const vector3 stir{
            noise2(m_turbulenceTime * 1.3f, 17.1f), noise2(m_turbulenceTime * 1.7f, 41.3f),
            noise2(m_turbulenceTime * 1.1f, 73.9f)};
        m_push += stir * (m_settings.strength * m_settings.turbulence);
    }
    m_ready = true;
}

vector3 Wind::at(const vector3& position) const
{
    if (!m_ready)
    {
        // Asked for before its first update, or right after a setting changed.
        work();
    }
    float share = 1.f;
    if (m_settings.radius > 0.f)
    {
        const float out = (position - m_center).length() / m_settings.radius;
        if (out >= 1.f)
        {
            return {};
        }
        share = 1.f - out * out;
    }
    if (m_settings.variation > 0.f)
    {
        const float x = position.x / m_settings.variationSize;
        const float z = position.z / m_settings.variationSize;
        share *= std::max(1.f + m_settings.variation * noise2(x + m_gustTime * 0.5f, z + 0.37f), 0.f);
    }
    return m_push * share;
}

} // namespace mh
