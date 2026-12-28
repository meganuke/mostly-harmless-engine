#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/NodeObject.h"

#include <cstdint>
#include <string>
#include <vector>

namespace mh
{

struct Matrix4;

class MH_API Sound : public NodeObject
{
public:
    Sound();
    ~Sound() override;

    void setClip(std::string clip);
    const std::string& clip() const { return m_clip; }

    // Empty or a single entry keeps playing clip. Two or more pick one file on each play().
    void setClips(std::vector<std::string> clips);
    const std::vector<std::string>& clips() const { return m_clips; }
    bool usesVariations() const { return m_clips.size() >= 2; }
    // In variation mode this is the file chosen for the current play, or empty when none exist.
    const std::string& playbackClip() const { return usesVariations() ? m_activeClip : m_clip; }

    void setPlayOnLoad(bool enabled) { m_playOnLoad = enabled; }
    bool playOnLoad() const { return m_playOnLoad; }

    void setLoop(bool loop);
    bool loop() const { return m_loop; }

    void setPlaying(bool playing);
    bool playing() const { return m_playing; }

    void setVolume(float volume);
    float volume() const { return m_volume; }

    void setPitch(float pitch);
    float pitch() const { return m_pitch; }

    void setMute(bool mute);
    bool mute() const { return m_mute; }

    void setSpatial(bool spatial);
    bool spatial() const { return m_spatial; }

    void setBus(audio::Bus bus);
    audio::Bus bus() const { return m_bus; }

    void setRefDistance(float distance);
    float refDistance() const { return m_refDistance; }

    void setMaxDistance(float distance);
    float maxDistance() const { return m_maxDistance; }

    void play();
    void stop();
    void pause();

    // Whether a sound starts by itself when it is attached to a node, by `playOnLoad` or
    // `playing`. On unless set, for every sound of the process. The editor turns it off:
    // there a sound is heard only when it is played by hand (play, setPlaying(true)), and
    // until then `playing` stays as the scene has it, which is what is saved.
    static void setAutoPlay(bool enabled);
    static bool autoPlay();
    // Whether its source is sounding now.
    bool sounding() const;

    // How loud the clip is where it is playing now, 0 to 1 (audio::sourceLevel): 0 when it
    // is not playing. What a mouth follows (ExpressionLife::lipParameter).
    float level() const;

    // Sync 3D position from node world matrix; refresh playing flag for one-shots.
    void update(const Matrix4& world);

protected:
    void onAttached(Node* node) override;
    void onDetached() override;

private:
    friend void flushPendingSoundSources();
    void ensureSource();
    // OpenAL calls. Only the thread that called audio::init.
    void ensureSourceBody();
    // g_pendingMutex is held by the caller.
    void dropPending();
    void releaseSource();
    audio::SourceDesc makeDesc() const;
    bool chooseClip();
    std::uint32_t nextIndex(std::uint32_t count);

    std::string m_clip{"audio/beep.wav"};
    bool m_playOnLoad = true;
    bool m_loop = true;
    bool m_playing = true;
    float m_volume = 1.f;
    float m_pitch = 1.f;
    bool m_mute = false;
    bool m_spatial = true;
    audio::Bus m_bus = audio::Bus::Sfx;
    float m_refDistance = 1.f;
    float m_maxDistance = 50.f;
    audio::SourceId m_sourceId = 0;
    // Set on a thread other than the OpenAL owner. Cleared when that thread creates it.
    bool m_sourcePending = false;
    bool m_startedPlayOnLoad = false;
    // Play after first update pose sync so 3D sources are not heard at origin.
    bool m_deferPlay = false;
    std::vector<std::string> m_clips;
    std::string m_activeClip;
    int m_lastIndex = -1;
    std::uint32_t m_rngState = 1;
    bool m_paused = false;
    // True after a variation has been heard, so a pause is not treated as the clip ending.
    bool m_variationHeard = false;
    // Appended. play() was called and stop() was not since: `playing` is the source's own
    // state, kept up as it plays. False for a sound that was never started (setAutoPlay
    // off), whose `playing` is still what the scene said.
    bool m_playRequested = false;
};

} // namespace mh
