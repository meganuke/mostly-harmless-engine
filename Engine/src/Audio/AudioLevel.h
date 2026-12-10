#pragma once

#include <cmath>
#include <cstddef>
#include <vector>

// How loud a clip is over time, for both audio backends: the RMS of each hundredth of a
// second, all channels together.
namespace mh::audio::detail
{

constexpr float kLevelHop = 0.01f;

// fullScale is the sample value that is 1: 32768 for 16-bit, 1 for float.
template <typename Sample>
std::vector<float> levelEnvelope(const Sample* samples, std::size_t frames, int channels, int rate, float fullScale)
{
    std::vector<float> levels;
    if (!samples || frames == 0 || channels <= 0 || rate <= 0)
    {
        return levels;
    }
    const std::size_t hop = static_cast<std::size_t>(std::max(1.f, static_cast<float>(rate) * kLevelHop));
    levels.reserve(frames / hop + 1);
    for (std::size_t start = 0; start < frames; start += hop)
    {
        const std::size_t end = std::min(frames, start + hop);
        double sum = 0.0;
        for (std::size_t i = start * static_cast<std::size_t>(channels); i < end * static_cast<std::size_t>(channels); ++i)
        {
            const double value = static_cast<double>(samples[i]) / static_cast<double>(fullScale);
            sum += value * value;
        }
        const double count = static_cast<double>((end - start) * static_cast<std::size_t>(channels));
        levels.push_back(static_cast<float>(std::min(1.0, std::sqrt(sum / count))));
    }
    return levels;
}

inline float levelAt(const std::vector<float>& levels, float seconds)
{
    if (levels.empty() || !(seconds >= 0.f))
    {
        return 0.f;
    }
    const float at = seconds / kLevelHop;
    const std::size_t index = static_cast<std::size_t>(at);
    if (index >= levels.size())
    {
        return 0.f;
    }
    const float next = index + 1 < levels.size() ? levels[index + 1] : 0.f;
    return levels[index] + (next - levels[index]) * (at - static_cast<float>(index));
}

} // namespace mh::audio::detail
