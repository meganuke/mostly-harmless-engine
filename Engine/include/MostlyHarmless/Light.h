#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Frustum.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Vector3.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace mh
{

// Per submitted frame, not per scene. The uniform block stays this size.
// Every backend keeps the lights in a uniform buffer (about 41 KB at 512), so the
// shader constant MAX_LIGHTS must match. The shadow maps of the lights that cast
// are tiles of one atlas (Render/ShadowAtlas.h), 128 MB whatever the scene holds.
constexpr int kMaxLights = 512;
// The reactive fog column walks the lights once per fog texel and reads only this many.
// The lighting passes read the lights of each pixel from a clustered grid (LightClusters.h).
constexpr int kPerPixelMaxLights = 32;
constexpr int kMaxShadowLights = 16;

enum class LightType
{
    Point = 0,
    Directional = 1,
    Spot = 2
};

enum class ShadowType
{
    Hard = 0,
    Soft = 1
};

enum class ShadowQuality
{
    Low = 0,
    Medium = 1,
    High = 2
};

struct LightData
{
    vector3 position;
    vector3 direction{0.f, 0.f, -1.f};
    vector3 color{1.f, 1.f, 1.f};
    float intensity = 1.f;
    float range = 10.f;
    float innerConeDegrees = 15.f;
    float outerConeDegrees = 30.f;
    LightType type = LightType::Point;
    bool castShadows = true;
    ShadowType shadowType = ShadowType::Soft;
    float shadowStrength = 1.f;
    ShadowQuality shadowQuality = ShadowQuality::High;
    // How wide a directional light looks in the sky, in degrees across. Only the sun's
    // contact-hardening shadow reads it (Soft at High, directional_cascade.glsl): its
    // penumbra widens by the tangent of half this angle per metre between the occluder
    // and the receiver. 2 by default, about four suns; the real sun is 0.53. 0 leaves only
    // the smallest penumbra.
    float angularDiameterDegrees = 2.f;
    // How much of a point or spot light the air scatters, when the scene's light shafts
    // are on (LightShafts.h): 0, the default, none. A directional light does not read it.
    float shafts = 0.f;
    // The hidden light that tells where the sky is blocked (Sky.h). It adds no light: the
    // lighting passes skip it and only its 256 m shadow cascade is drawn.
    bool skyOccluder = false;
    // Which light this is, the same value every frame, or 0 when the caller has none. The
    // shadow atlas keeps a light's tiles by it (Render/ShadowAtlas.h). The order of a
    // frame's lights changes as the camera moves, so the index does not say.
    std::uint64_t id = 0;
};

// The widest a light may look: 20 degrees across, past which the penumbra is at its
// cap (kShadowPenumbraMax) under anything taller than a few centimetres.
constexpr float kMaxLightAngularDiameter = 20.f;

inline float clampLightAngularDiameter(float degrees)
{
    if (!(degrees > 0.f))
    {
        return 0.f;
    }
    return degrees < kMaxLightAngularDiameter ? degrees : kMaxLightAngularDiameter;
}

// The most of a light the air may scatter (LightData::shafts).
constexpr float kMaxLightShafts = 16.f;

inline float clampLightShafts(float amount)
{
    if (!(amount > 0.f))
    {
        return 0.f;
    }
    return amount < kMaxLightShafts ? amount : kMaxLightShafts;
}

// What the shaders take (lightSpot.w, MH_SHADOW_SUN_SPREAD): the tangent of the angular
// radius, the penumbra's widening per metre from the occluder.
inline float lightSunSpread(const LightData& light)
{
    return std::tan(clampLightAngularDiameter(light.angularDiameterDegrees) * 0.5f * 0.0174532925f);
}

// Cube slot per submitted light. Lights that do not cast store -1.
// The returned count is how many cubes the shadow array must hold.
inline int assignShadowCubeSlots(const LightData* lights, int count, int* slots, int slotCount)
{
    if (!slots || slotCount <= 0)
    {
        return 0;
    }
    for (int i = 0; i < slotCount; ++i)
    {
        slots[i] = -1;
    }
    if (!lights || count <= 0)
    {
        return 0;
    }
    int cubes = 0;
    const int n = count < slotCount ? count : slotCount;
    for (int i = 0; i < n && i < kMaxShadowLights && cubes < kMaxShadowLights; ++i)
    {
        const LightData& light = lights[i];
        if (!light.castShadows || light.shadowStrength <= 0.f)
        {
            continue;
        }
        slots[i] = cubes;
        ++cubes;
    }
    return cubes;
}

// Range sphere for a point light. A spot uses the cone, which is tighter than
// that sphere when the cone points away from the view. A directional has no volume.
inline Aabb localLightBounds(const LightData& light)
{
    Aabb box;
    if (light.type == LightType::Directional || !(light.range > 0.f))
    {
        return box;
    }
    if (light.type != LightType::Spot || !(light.outerConeDegrees < 89.f))
    {
        const vector3 radius{light.range, light.range, light.range};
        box.empty = false;
        box.min = light.position - radius;
        box.max = light.position + radius;
        return box;
    }
    const vector3 direction = light.direction.normalized();
    if (direction.lengthSquared() <= 1.0e-8f)
    {
        const vector3 radius{light.range, light.range, light.range};
        box.empty = false;
        box.min = light.position - radius;
        box.max = light.position + radius;
        return box;
    }
    const float radians = light.outerConeDegrees * 0.0174532925f;
    const float radius = light.range * std::tan(radians);
    const vector3 base = light.position + direction * light.range;
    const vector3 helper = std::fabs(direction.y) < 0.9f ? vector3{0.f, 1.f, 0.f} : vector3{1.f, 0.f, 0.f};
    const vector3 side = cross(direction, helper).normalized();
    const vector3 up = cross(side, direction);
    expandAabb(box, light.position);
    expandAabb(box, base + side * radius);
    expandAabb(box, base - side * radius);
    expandAabb(box, base + up * radius);
    expandAabb(box, base - up * radius);
    return box;
}

// A local light that made the cut last frame keeps its place until another one
// beats it by this fraction of its own range. Without it, two lights at about the
// same distance trade the last slot every frame as the camera moves.
constexpr float kLightKeepMargin = 0.25f;

// One per view, kept across frames. Holds last frame's cut and the ranking
// buffer, so a frame under the cap allocates nothing.
struct LightSelectionState
{
    struct Rank
    {
        int index = 0;
        float score = 0.f;
        float cutScore = 0.f;
    };
    std::vector<std::uint64_t> kept; // sorted keys of the local lights submitted last frame
    std::vector<Rank> ranks;
};

// Directionals first: they cover the whole view and must keep a shadow slot.
// A point or spot is kept when its volume meets the frustum. Past the cap, the
// nearest influence wins. A null frustum keeps every local light and still caps.
// keys (one stable id per light) and state are optional and go together: with
// both, the cut past the cap is sticky. The output order is always nearest first.
inline int selectFrameLights(
    const LightData* lights,
    int count,
    const Frustum* frustum,
    const vector3& camera,
    LightData* out,
    int outCap,
    const std::uint64_t* keys = nullptr,
    LightSelectionState* state = nullptr)
{
    using Rank = LightSelectionState::Rank;
    const bool sticky = keys && state;
    if (!out || outCap <= 0 || !lights || count <= 0)
    {
        if (state)
        {
            state->kept.clear();
        }
        return 0;
    }
    int written = 0;
    for (int i = 0; i < count && written < outCap; ++i)
    {
        if (lights[i].type == LightType::Directional)
        {
            out[written++] = lights[i];
        }
    }

    std::vector<Rank> localRanks;
    std::vector<Rank>& locals = state ? state->ranks : localRanks;
    locals.clear();
    for (int i = 0; i < count; ++i)
    {
        const LightData& light = lights[i];
        if (light.type == LightType::Directional || !(light.range > 0.f))
        {
            continue;
        }
        if (frustum && !frustumContains(*frustum, localLightBounds(light)))
        {
            continue;
        }
        const float score = (light.position - camera).length() - light.range;
        float cutScore = score;
        if (sticky && std::binary_search(state->kept.begin(), state->kept.end(), keys[i]))
        {
            cutScore -= light.range * kLightKeepMargin;
        }
        locals.push_back(Rank{i, score, cutScore});
    }

    const std::size_t room = static_cast<std::size_t>(outCap - written);
    if (locals.size() > room)
    {
        // Only the cut uses the sticky score. The survivors are ordered below.
        std::partial_sort(
            locals.begin(),
            locals.begin() + static_cast<std::ptrdiff_t>(room),
            locals.end(),
            [](const Rank& a, const Rank& b) {
                if (a.cutScore != b.cutScore)
                {
                    return a.cutScore < b.cutScore;
                }
                return a.index < b.index;
            });
        locals.resize(room);
    }
    std::sort(locals.begin(), locals.end(), [](const Rank& a, const Rank& b) {
        if (a.score != b.score)
        {
            return a.score < b.score;
        }
        return a.index < b.index;
    });
    for (const Rank& rank : locals)
    {
        out[written++] = lights[rank.index];
    }
    if (state)
    {
        state->kept.clear();
        if (keys)
        {
            for (const Rank& rank : locals)
            {
                state->kept.push_back(keys[rank.index]);
            }
            std::sort(state->kept.begin(), state->kept.end());
        }
    }
    return written;
}

// First directional that owns a cube. The screen mask stores only that light.
// Other directionals stay on the in-shader kernel. -1 when there is no sun.
inline int firstDirectionalShadowIndex(const LightData* lights, int count, const int* slots, int slotCount)
{
    if (!lights || !slots || count <= 0 || slotCount <= 0)
    {
        return -1;
    }
    const int n = count < slotCount ? count : slotCount;
    for (int i = 0; i < n && i < kMaxShadowLights; ++i)
    {
        const LightData& light = lights[i];
        if (light.type == LightType::Directional && light.castShadows && light.shadowStrength > 0.f &&
            slots[i] >= 0 && !light.skyOccluder)
        {
            return i;
        }
    }
    return -1;
}

class MH_API Light : public NodeObject
{
public:
    Light() : NodeObject(NodeObjectKind::Light) {}

    void setType(LightType type) { m_type = type; }
    LightType type() const { return m_type; }

    void setColor(const vector3& color) { m_color = color; }
    const vector3& color() const { return m_color; }

    void setIntensity(float intensity) { m_intensity = intensity; }
    float intensity() const { return m_intensity; }

    void setRange(float range) { m_range = range; }
    float range() const { return m_range; }

    void setInnerCone(float degrees) { m_innerCone = degrees; }
    float innerCone() const { return m_innerCone; }

    void setOuterCone(float degrees) { m_outerCone = degrees; }
    float outerCone() const { return m_outerCone; }

    void setCastShadows(bool castShadows) { m_castShadows = castShadows; }
    bool castShadows() const { return m_castShadows; }

    void setShadowType(ShadowType type) { m_shadowType = type; }
    ShadowType shadowType() const { return m_shadowType; }

    void setShadowStrength(float strength)
    {
        if (strength < 0.f)
        {
            strength = 0.f;
        }
        if (strength > 1.f)
        {
            strength = 1.f;
        }
        m_shadowStrength = strength;
    }
    float shadowStrength() const { return m_shadowStrength; }

    void setShadowQuality(ShadowQuality quality) { m_shadowQuality = quality; }
    ShadowQuality shadowQuality() const { return m_shadowQuality; }

    // LightData::angularDiameterDegrees, held to 0..kMaxLightAngularDiameter.
    void setAngularDiameter(float degrees) { m_angularDiameter = clampLightAngularDiameter(degrees); }
    float angularDiameter() const { return m_angularDiameter; }

    // LightData::shafts, held to 0..kMaxLightShafts. A value that is not a number is 0.
    void setShafts(float amount) { m_shafts = clampLightShafts(amount); }
    float shafts() const { return m_shafts; }

    LightData data() const
    {
        LightData result;
        result.color = m_color;
        result.intensity = m_intensity;
        result.range = m_range;
        result.innerConeDegrees = m_innerCone;
        result.outerConeDegrees = m_outerCone;
        result.type = m_type;
        result.castShadows = m_castShadows;
        result.shadowType = m_shadowType;
        result.shadowStrength = m_shadowStrength;
        result.shadowQuality = m_shadowQuality;
        result.angularDiameterDegrees = m_angularDiameter;
        result.shafts = m_shafts;
        return result;
    }

private:
    LightType m_type = LightType::Point;
    vector3 m_color{1.f, 0.95f, 0.85f};
    float m_intensity = 4.f;
    float m_range = 12.f;
    float m_innerCone = 15.f;
    float m_outerCone = 30.f;
    bool m_castShadows = true;
    ShadowType m_shadowType = ShadowType::Soft;
    float m_shadowStrength = 1.f;
    ShadowQuality m_shadowQuality = ShadowQuality::High;
    float m_angularDiameter = 2.f;
    float m_shafts = 0.f;
};

} // namespace mh
