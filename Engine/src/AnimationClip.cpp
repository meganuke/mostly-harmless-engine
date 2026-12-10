#include "MostlyHarmless/AnimationClip.h"
#include "FilesJson.h"

#include "MostlyHarmless/Log.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <fstream>

namespace mh
{
namespace
{

bool readVec3(const nlohmann::json& value, vector3& out)
{
    if (!value.is_array() || value.size() < 3 || !value[0].is_number() || !value[1].is_number() ||
        !value[2].is_number())
    {
        return false;
    }
    out = {value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

bool readQuat(const nlohmann::json& value, quaternion& out)
{
    if (!value.is_array() || value.size() < 4 || !value[0].is_number() || !value[1].is_number() ||
        !value[2].is_number() || !value[3].is_number())
    {
        return false;
    }
    out = quaternion{
        value[0].get<float>(),
        value[1].get<float>(),
        value[2].get<float>(),
        value[3].get<float>()};
    out = out.normalized();
    return true;
}

template <typename Key>
void sortByTime(std::vector<Key>& keys)
{
    std::stable_sort(keys.begin(), keys.end(), [](const Key& a, const Key& b) { return a.time < b.time; });
}

float maxKeyTime(const AnimationClip& clip)
{
    float maxTime = 0.f;
    for (const AnimTrack& track : clip.tracks)
    {
        for (const AnimVecKey& key : track.positions)
        {
            maxTime = std::max(maxTime, key.time);
        }
        for (const AnimQuatKey& key : track.rotations)
        {
            maxTime = std::max(maxTime, key.time);
        }
        for (const AnimVecKey& key : track.scales)
        {
            maxTime = std::max(maxTime, key.time);
        }
    }
    for (const AnimEventKey& event : clip.events)
    {
        maxTime = std::max(maxTime, event.time);
    }
    for (const AnimParameterTrack& track : clip.parameters)
    {
        for (const AnimFloatKey& key : track.keys)
        {
            maxTime = std::max(maxTime, key.time);
        }
    }
    return maxTime;
}

} // namespace

bool sampleAnimParameter(const AnimParameterTrack& track, float time, float& out)
{
    const std::vector<AnimFloatKey>& keys = track.keys;
    if (keys.empty())
    {
        return false;
    }
    if (keys.size() == 1 || time <= keys.front().time)
    {
        out = keys.front().value;
        return true;
    }
    if (time >= keys.back().time)
    {
        out = keys.back().value;
        return true;
    }
    std::size_t lo = 0;
    std::size_t hi = keys.size() - 1;
    while (hi > lo + 1)
    {
        const std::size_t mid = lo + (hi - lo) / 2;
        if (keys[mid].time <= time)
        {
            lo = mid;
        }
        else
        {
            hi = mid;
        }
    }
    const float t0 = keys[lo].time;
    const float t1 = keys[hi].time;
    const float u = (t1 > t0) ? ((time - t0) / (t1 - t0)) : 0.f;
    out = keys[lo].value + (keys[hi].value - keys[lo].value) * u;
    return true;
}

bool loadAnimationClip(const std::filesystem::path& path, AnimationClip& out, std::string* error)
{
    out = {};
    mh::JsonFile file(path);
    if (!file)
    {
        if (error)
        {
            *error = "Could not open animation clip";
        }
        return false;
    }

    nlohmann::json json;
    try
    {
        file >> json;
    }
    catch (const std::exception& ex)
    {
        if (error)
        {
            *error = ex.what();
        }
        return false;
    }
    if (!json.is_object())
    {
        if (error)
        {
            *error = "Animation clip JSON is not an object";
        }
        return false;
    }

    AnimationClip clip;
    clip.duration = json.value("duration", 0.f);
    if (json.contains("tracks") && json["tracks"].is_array())
    {
        for (const auto& entry : json["tracks"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            AnimTrack track;
            track.path = entry.value("path", std::string{});
            if (entry.contains("positions") && entry["positions"].is_array())
            {
                for (const auto& keyJson : entry["positions"])
                {
                    if (!keyJson.is_object() || !keyJson.contains("v"))
                    {
                        continue;
                    }
                    AnimVecKey key;
                    key.time = keyJson.value("t", 0.f);
                    if (readVec3(keyJson["v"], key.value))
                    {
                        track.positions.push_back(key);
                    }
                }
            }
            if (entry.contains("rotations") && entry["rotations"].is_array())
            {
                for (const auto& keyJson : entry["rotations"])
                {
                    if (!keyJson.is_object() || !keyJson.contains("v"))
                    {
                        continue;
                    }
                    AnimQuatKey key;
                    key.time = keyJson.value("t", 0.f);
                    if (readQuat(keyJson["v"], key.value))
                    {
                        track.rotations.push_back(key);
                    }
                }
            }
            if (entry.contains("scales") && entry["scales"].is_array())
            {
                for (const auto& keyJson : entry["scales"])
                {
                    if (!keyJson.is_object() || !keyJson.contains("v"))
                    {
                        continue;
                    }
                    AnimVecKey key;
                    key.time = keyJson.value("t", 0.f);
                    if (readVec3(keyJson["v"], key.value))
                    {
                        track.scales.push_back(key);
                    }
                }
            }
            sortByTime(track.positions);
            sortByTime(track.rotations);
            sortByTime(track.scales);
            clip.tracks.push_back(std::move(track));
        }
    }
    if (json.contains("events") && json["events"].is_array())
    {
        for (const auto& entry : json["events"])
        {
            if (!entry.is_object())
            {
                continue;
            }
            AnimEventKey event;
            event.time = entry.value("t", 0.f);
            event.message = entry.value("message", std::string{});
            if (entry.contains("args") && entry["args"].is_object())
            {
                for (const auto& [name, value] : entry["args"].items())
                {
                    if (value.is_boolean())
                    {
                        event.args.set(name, value.get<bool>());
                    }
                    else if (value.is_number_integer())
                    {
                        event.args.set(name, value.get<int>());
                    }
                    else if (value.is_number())
                    {
                        event.args.set(name, value.get<float>());
                    }
                    else if (value.is_string())
                    {
                        event.args.set(name, value.get<std::string>());
                    }
                    else if (value.is_array() && value.size() == 3 && value[0].is_number() && value[1].is_number() &&
                             value[2].is_number())
                    {
                        event.args.set(name, vector3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()});
                    }
                    else
                    {
                        logError(
                            "Animation clip event '%s': args.%s must be true or false, a number, a text or three numbers",
                            event.message.c_str(),
                            name.c_str());
                    }
                }
            }
            if (!event.message.empty())
            {
                clip.events.push_back(std::move(event));
            }
        }
        sortByTime(clip.events);
    }
    if (json.contains("parameters") && json["parameters"].is_array())
    {
        for (const auto& entry : json["parameters"])
        {
            if (!entry.is_object() || !entry.contains("name") || !entry["name"].is_string())
            {
                continue;
            }
            AnimParameterTrack track;
            track.name = entry["name"].get<std::string>();
            if (track.name.empty() || !entry.contains("keys") || !entry["keys"].is_array())
            {
                continue;
            }
            for (const auto& keyJson : entry["keys"])
            {
                if (!keyJson.is_object() || !keyJson.contains("v") || !keyJson["v"].is_number())
                {
                    continue;
                }
                AnimFloatKey key;
                key.time = keyJson.value("t", 0.f);
                key.value = keyJson["v"].get<float>();
                if (std::isfinite(key.time) && std::isfinite(key.value))
                {
                    track.keys.push_back(key);
                }
            }
            sortByTime(track.keys);
            if (!track.keys.empty())
            {
                clip.parameters.push_back(std::move(track));
            }
        }
    }
    if (!(clip.duration > 0.f))
    {
        clip.duration = maxKeyTime(clip);
    }
    out = std::move(clip);
    return true;
}

} // namespace mh
