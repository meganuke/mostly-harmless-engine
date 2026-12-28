#include "MostlyHarmless/Sound.h"
#include "MostlyHarmless/Files.h"

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/Paths.h"

#include <atomic>
#include <filesystem>
#include <mutex>

namespace mh
{
namespace
{

bool clipFileExists(const std::string& clip)
{
    if (clip.empty())
    {
        return false;
    }
    std::error_code ec;
    return mh::files::exists(resolveResourcePath(std::filesystem::path(clip)));
}

// Sound::setAutoPlay.
std::atomic<bool> g_autoPlay{true};
std::mutex g_pendingMutex;
std::vector<Sound*> g_pendingSounds;
std::atomic<int> g_deferredSources{0};

} // namespace

namespace audio
{

int deferredSourceCount()
{
    return g_deferredSources.load();
}

} // namespace audio

void flushPendingSoundSources()
{
    if (!audio::onAudioThread())
    {
        return;
    }
    // Hold the mutex across create so a load thread cannot destroy the Sound mid-call.
    std::lock_guard<std::mutex> lock(g_pendingMutex);
    for (Sound* sound : g_pendingSounds)
    {
        if (!sound)
        {
            continue;
        }
        sound->m_sourcePending = false;
        sound->ensureSourceBody();
    }
    g_pendingSounds.clear();
    g_deferredSources.store(0);
}

Sound::Sound()
    : NodeObject(NodeObjectKind::Sound)
    , m_rngState(static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(this)) * 0x9E3779B9u ^ 0xA341316Cu)
{
    if (m_rngState == 0)
    {
        m_rngState = 1;
    }
}

Sound::~Sound()
{
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        dropPending();
    }
    releaseSource();
}

audio::SourceDesc Sound::makeDesc() const
{
    audio::SourceDesc desc;
    desc.clip = usesVariations() ? m_activeClip : m_clip;
    desc.loop = m_loop && !usesVariations();
    desc.spatial = m_spatial;
    desc.volume = m_volume;
    desc.pitch = m_pitch;
    desc.mute = m_mute;
    desc.bus = m_bus;
    desc.refDistance = m_refDistance;
    desc.maxDistance = m_maxDistance;
    return desc;
}

void Sound::dropPending()
{
    if (!m_sourcePending)
    {
        return;
    }
    m_sourcePending = false;
    for (auto it = g_pendingSounds.begin(); it != g_pendingSounds.end(); ++it)
    {
        if (*it == this)
        {
            g_pendingSounds.erase(it);
            break;
        }
    }
    g_deferredSources.fetch_sub(1);
}

void Sound::ensureSourceBody()
{
    if (m_sourceId != 0 || !audio::ready())
    {
        return;
    }
    if (usesVariations())
    {
        if (m_activeClip.empty())
        {
            return;
        }
    }
    else if (m_clip.empty())
    {
        return;
    }
    m_sourceId = audio::createSource(makeDesc());
}

void Sound::ensureSource()
{
    if (m_sourceId != 0)
    {
        return;
    }
    if (!audio::onAudioThread())
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        if (!m_sourcePending)
        {
            m_sourcePending = true;
            g_pendingSounds.push_back(this);
            g_deferredSources.fetch_add(1);
        }
        return;
    }
    {
        std::lock_guard<std::mutex> lock(g_pendingMutex);
        dropPending();
    }
    ensureSourceBody();
}

std::uint32_t Sound::nextIndex(std::uint32_t count)
{
    m_rngState = m_rngState * 1664525u + 1013904223u;
    if (m_rngState == 0)
    {
        m_rngState = 1;
    }
    return count == 0 ? 0u : m_rngState % count;
}

bool Sound::chooseClip()
{
    m_activeClip.clear();
    if (!usesVariations())
    {
        return false;
    }

    std::vector<int> playable;
    playable.reserve(m_clips.size());
    for (int i = 0; i < static_cast<int>(m_clips.size()); ++i)
    {
        if (clipFileExists(m_clips[static_cast<std::size_t>(i)]))
        {
            playable.push_back(i);
        }
    }
    if (playable.empty())
    {
        return false;
    }

    std::vector<int> choices = playable;
    if (choices.size() >= 2 && m_lastIndex >= 0)
    {
        for (std::size_t i = 0; i < choices.size(); ++i)
        {
            if (choices[i] == m_lastIndex)
            {
                choices.erase(choices.begin() + static_cast<std::ptrdiff_t>(i));
                break;
            }
        }
    }
    if (choices.empty())
    {
        choices = playable;
    }

    const int picked = choices[nextIndex(static_cast<std::uint32_t>(choices.size()))];
    m_lastIndex = picked;
    m_activeClip = m_clips[static_cast<std::size_t>(picked)];
    return true;
}

void Sound::releaseSource()
{
    if (m_sourceId == 0)
    {
        return;
    }
    audio::destroySource(m_sourceId);
    m_sourceId = 0;
}

void Sound::onAttached(Node*)
{
    ensureSource();
    // playOnLoad starts even when playing was authored false (decoupled).
    // Defer AL play until update() syncs world position (avoids 3D pop at origin).
    // Not where sounds do not start by themselves (an editor): it waits for play().
    if (g_autoPlay.load() && !m_startedPlayOnLoad && (m_playOnLoad || m_playing))
    {
        m_deferPlay = true;
    }
}

void Sound::setAutoPlay(bool enabled)
{
    g_autoPlay.store(enabled);
}

bool Sound::autoPlay()
{
    return g_autoPlay.load();
}

bool Sound::sounding() const
{
    return m_sourceId != 0 && audio::sourcePlaying(m_sourceId);
}

void Sound::onDetached()
{
    stop();
    releaseSource();
    m_startedPlayOnLoad = false;
    m_deferPlay = false;
}

void Sound::setClip(std::string clip)
{
    if (clip == m_clip)
    {
        return;
    }
    m_clip = std::move(clip);
    if (usesVariations())
    {
        return;
    }
    // One that was never started has nothing to go on with.
    const bool wasPlaying = m_playing && m_playRequested && (m_sourceId == 0 || audio::sourcePlaying(m_sourceId));
    releaseSource();
    ensureSource();
    if (wasPlaying && m_playing && node())
    {
        play();
    }
}

void Sound::setClips(std::vector<std::string> clips)
{
    if (clips == m_clips)
    {
        return;
    }
    const bool restart = node() && m_playing && m_playRequested && !m_paused
        && (m_sourceId == 0 || audio::sourcePlaying(m_sourceId));
    m_clips = std::move(clips);
    m_lastIndex = -1;
    m_activeClip.clear();
    m_variationHeard = false;
    if (!node())
    {
        return;
    }
    releaseSource();
    if (restart)
    {
        play();
    }
}

void Sound::setLoop(bool loop)
{
    m_loop = loop;
    if (m_sourceId != 0)
    {
        audio::setSourceLoop(m_sourceId, m_loop && !usesVariations());
    }
}

void Sound::setPlaying(bool playing)
{
    // Before attach: store intent only — do not create/play Soft source at origin.
    if (!node())
    {
        m_playing = playing;
        return;
    }
    if (playing)
    {
        play();
    }
    else
    {
        stop();
    }
}

void Sound::setVolume(float volume)
{
    m_volume = volume;
    if (m_sourceId != 0)
    {
        audio::setSourceVolume(m_sourceId, m_volume);
    }
}

void Sound::setPitch(float pitch)
{
    m_pitch = pitch;
    if (m_sourceId != 0)
    {
        audio::setSourcePitch(m_sourceId, m_pitch);
    }
}

void Sound::setMute(bool mute)
{
    m_mute = mute;
    if (m_sourceId != 0)
    {
        audio::setSourceMute(m_sourceId, m_mute);
    }
}

void Sound::setSpatial(bool spatial)
{
    m_spatial = spatial;
    if (m_sourceId != 0)
    {
        audio::setSourceSpatial(m_sourceId, m_spatial);
    }
}

void Sound::setBus(audio::Bus bus)
{
    m_bus = bus;
    if (m_sourceId != 0)
    {
        audio::setSourceBus(m_sourceId, m_bus);
    }
}

void Sound::setRefDistance(float distance)
{
    m_refDistance = distance;
    if (m_sourceId != 0)
    {
        audio::setSourceDistances(m_sourceId, m_refDistance, m_maxDistance);
    }
}

void Sound::setMaxDistance(float distance)
{
    m_maxDistance = distance;
    if (m_sourceId != 0)
    {
        audio::setSourceDistances(m_sourceId, m_refDistance, m_maxDistance);
    }
}

void Sound::play()
{
    m_playing = true;
    m_playRequested = true;
    m_paused = false;
    m_deferPlay = false;
    if (usesVariations())
    {
        m_variationHeard = false;
        const std::string previous = m_activeClip;
        if (!chooseClip())
        {
            releaseSource();
            return;
        }
        if (previous != m_activeClip)
        {
            releaseSource();
        }
    }
    ensureSource();
    if (m_sourceId != 0 && audio::playSource(m_sourceId) && usesVariations())
    {
        m_variationHeard = true;
    }
}

void Sound::stop()
{
    m_playing = false;
    m_playRequested = false;
    m_paused = false;
    m_variationHeard = false;
    m_deferPlay = false;
    if (m_sourceId != 0)
    {
        audio::stopSource(m_sourceId);
    }
}

void Sound::pause()
{
    // Paused sources keep authored playing=true so Inspector/resume can continue.
    m_deferPlay = false;
    m_paused = true;
    if (m_sourceId != 0)
    {
        audio::pauseSource(m_sourceId);
    }
}

float Sound::level() const
{
    if (m_sourceId == 0 || !m_playing || m_paused)
    {
        return 0.f;
    }
    return audio::sourceLevel(m_sourceId);
}

void Sound::update(const Matrix4& world)
{
    if (m_sourcePending)
    {
        ensureSource();
    }
    const vector3 pos{world.m[12], world.m[13], world.m[14]};
    bool startedThisUpdate = false;
    const auto place = [&]() {
        if (m_sourceId != 0 && m_spatial)
        {
            audio::setSourcePosition(m_sourceId, pos);
        }
    };

    if (m_sourceId == 0 && !usesVariations())
    {
        if ((m_playing || m_deferPlay) && !m_clip.empty() && audio::ready())
        {
            ensureSource();
        }
    }

    place();

    if (m_deferPlay)
    {
        m_deferPlay = false;
        m_startedPlayOnLoad = true;
        play();
        startedThisUpdate = true;
        place();
    }

    // A variation chosen before the device was ready starts after the pose sync. Only one
    // that was played: a sound that waits for play() has `playing` from its scene.
    if (m_sourceId == 0 && usesVariations() && m_playing && m_playRequested && !m_paused && audio::ready())
    {
        if (m_activeClip.empty())
        {
            chooseClip();
        }
        ensureSource();
        place();
        if (m_sourceId != 0 && audio::playSource(m_sourceId))
        {
            m_variationHeard = true;
            startedThisUpdate = true;
        }
    }

    if (usesVariations())
    {
        if (m_sourceId != 0 && m_playing && !m_paused)
        {
            if (audio::sourcePlaying(m_sourceId))
            {
                m_variationHeard = true;
            }
            else if (m_variationHeard && !startedThisUpdate)
            {
                m_variationHeard = false;
                if (m_loop)
                {
                    play();
                    place();
                }
                else
                {
                    m_playing = false;
                }
            }
        }
    }
    else if (m_sourceId != 0 && m_playing && m_playRequested && !m_loop && !audio::sourcePlaying(m_sourceId))
    {
        m_playing = false;
    }
}

} // namespace mh
