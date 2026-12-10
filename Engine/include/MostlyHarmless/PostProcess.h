#pragma once

#include "MostlyHarmless/Api.h"

#include <string>
#include <vector>

namespace mh
{

// Camera-owned bloom knobs.
struct BloomSettings
{
    float strength = 0.15f;
    float threshold = 1.0f;
    float knee = 0.5f;   // soft-knee width (shader soft-threshold)
    float clamp = 20.f;  // highlight clamp
};

// Camera depth of field ("depthOfField" pass). What lies focusDistance metres along the
// view is sharp, and so is focusRange metres either side of it. Past that band the picture
// blurs, more with the distance: the blur reaches its widest, maxBlur, blurRange metres
// past the band. A game moves focusDistance to keep a character sharp.
struct DepthOfFieldSettings
{
    float focusDistance = 8.f;
    float focusRange = 2.f;
    float blurRange = 8.f;
    // The radius of the widest blur, in pixels of a picture 1080 lines high.
    float maxBlur = 6.f;
    // The same as blurRange for what is nearer than the sharp band: the metres in front of
    // it over which the blur reaches its widest. 0: the same as blurRange. Something close
    // to the lens goes soft over far fewer metres than the background does, so a shorter
    // range here is the wide blur of a figure in the foreground.
    float nearBlurRange = 0.f;
};

// The widest blur a camera can ask for. The pass takes a fixed number of taps, and past
// this radius they are too far apart to cover the disc.
constexpr float kDepthOfFieldMaxBlur = 12.f;

inline DepthOfFieldSettings sanitizeDepthOfField(DepthOfFieldSettings settings)
{
    const DepthOfFieldSettings defaults;
    const auto held = [](float value, float low, float high, float fallback) {
        // A NaN fails every comparison and takes the fallback.
        if (!(value >= low))
        {
            return value < low ? low : fallback;
        }
        return value > high ? high : value;
    };
    settings.focusDistance = held(settings.focusDistance, 0.f, 100000.f, defaults.focusDistance);
    settings.focusRange = held(settings.focusRange, 0.f, 100000.f, defaults.focusRange);
    settings.blurRange = held(settings.blurRange, 0.01f, 100000.f, defaults.blurRange);
    settings.maxBlur = held(settings.maxBlur, 0.f, kDepthOfFieldMaxBlur, defaults.maxBlur);
    settings.nearBlurRange = held(settings.nearBlurRange, 0.f, 100000.f, defaults.nearBlurRange);
    return settings;
}

// Camera vignette ("vignette" pass): the picture darkens toward its corners. strength is
// the share of the light lost in the corner itself, 0 to 1.
struct VignetteSettings
{
    float strength = 0.3f;
};

inline float clampVignette(float strength)
{
    if (!(strength > 0.f))
    {
        return 0.f;
    }
    return strength > 1.f ? 1.f : strength;
}

struct PostProcessPass
{
    std::string name;
    bool enabled = true;
    // ambientOcclusion stores ssao, hbao, or gtao. Other passes leave this empty.
    std::string mode;
};

class MH_API PostProcessStack
{
public:
    bool enabled() const { return m_enabled; }
    void setEnabled(bool enabled) { m_enabled = enabled; }

    bool empty() const { return m_passes.empty(); }
    const std::vector<PostProcessPass>& passes() const { return m_passes; }
    std::vector<PostProcessPass>& passes() { return m_passes; }

    void add(std::string name);
    void clear() { m_passes.clear(); }

    bool isPassEnabled(const std::string& name) const;
    void setPassEnabled(const std::string& name, bool enabled);

private:
    bool m_enabled = true;
    std::vector<PostProcessPass> m_passes;
};

// Camera screen occlusion. aoMode 0 is off, 1 is SSAO, 2 is HBAO, 3 is GTAO.
// A missing pass stays off. An ambientOcclusion pass with an unknown mode is SSAO.
struct ScreenOcclusionRequest
{
    int aoMode = 0;
    bool cavity = false;
    bool contact = false;
};

inline int screenOcclusionModeFromName(const std::string& mode)
{
    if (mode == "hbao")
    {
        return 2;
    }
    if (mode == "gtao")
    {
        return 3;
    }
    return 1;
}

inline ScreenOcclusionRequest screenOcclusionRequest(const PostProcessStack& stack)
{
    ScreenOcclusionRequest out;
    if (stack.isPassEnabled("ambientOcclusion"))
    {
        out.aoMode = 1;
        for (const auto& pass : stack.passes())
        {
            if (pass.name == "ambientOcclusion")
            {
                out.aoMode = screenOcclusionModeFromName(pass.mode);
                break;
            }
        }
    }
    out.cavity = stack.isPassEnabled("cavity");
    out.contact = stack.isPassEnabled("contactShadows");
    return out;
}

} // namespace mh
