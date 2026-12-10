#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>

namespace mh::audio
{

enum class Bus
{
    Master,
    Music,
    Sfx
};

// Listener pose for spatialization (world space). Default looks down -Z with +Y up.
struct ListenerPose
{
    vector3 position{0.f, 0.f, 0.f};
    vector3 forward{0.f, 0.f, -1.f};
    vector3 up{0.f, 1.f, 0.f};
};

// Returns false if no device; logged soft-fail. Idempotent.
// The calling thread owns the OpenAL context.
MH_API bool init();
MH_API void shutdown(); // idempotent; releases ALC/AL objects
MH_API bool ready(); // true if context live
// True on the thread that called init. Other threads must not call alGenSources.
MH_API bool onAudioThread();
MH_API void update(); // drain sounds queued off-thread; purge one-shots; pump music
MH_API int persistentSourceCount();
MH_API int generatedSourceCount();
// ensureSource calls still waiting for the audio thread.
MH_API int deferredSourceCount();

MH_API void setMasterGain(float gain); // 0..1+, clamped reasonably
MH_API void setMuted(bool muted);

// Bus gains. Master aliases setMasterGain / master listener gain.
// Music/Sfx apply to the music source and one-shot sources respectively.
// Mute still silences the listener (all buses).
MH_API void setBusGain(Bus bus, float gain);
MH_API float busGain(Bus bus);

// Fire-and-forget one-shot. path relative to contentDir() or absolute.
// Missing file / not ready → logError/logInfo, no crash, return false.
// Uses Sfx bus gain on the source. Always 2D/UI: AL_SOURCE_RELATIVE true at origin.
MH_API bool playOneShot(const std::string& path);

// 3D one-shot at world position (spatialize). Uses Sfx bus. AL_SOURCE_RELATIVE false.
// Never loops. Prefers mono WAV for proper HRTF/distance spatialize.
MH_API bool playOneShot3D(const std::string& path, const vector3& worldPos);

// Update OpenAL listener position + orientation (at=forward, then up).
MH_API void setListener(const ListenerPose& pose);

// OpenAL Soft HRTF via ALC_SOFT_HRTF + alcResetDeviceSOFT. Soft-fails if unavailable.
MH_API bool setHrtfEnabled(bool enabled);
MH_API bool hrtfEnabled();

// EFX reverb (ALC_EXT_EFX). Soft-fails / no-ops if EFX missing.
MH_API bool setReverbEnabled(bool enabled);
MH_API bool reverbEnabled();
// Wet 0..1 for global aux-slot gain (subsequent / connected 3D sources).
MH_API void setReverbWet(float wet);

// Occlusion/obstruction hooks (no geometry). Values Soft-style:
//   directGain  — AL_LOWPASS_GAIN on direct path (0=blocked .. 1=clear)
//   directLF    — AL_LOWPASS_GAINHF (HF attenuation; 0=muffled .. 1=clear)
//   sendGain    — wet/send scale for next 3D sources (0=no reverb send .. 1=full)
// Stored as global defaults applied when creating each playOneShot3D source.
MH_API void setOcclusionParams(float directGain, float directLF, float sendGain);

// Streamed music (one music slot). loop=true loops after EOF.
// Decodes on a worker thread; OpenAL buffer queue on the main thread via update().
// Music stays 2D/relative; never spatialized.
MH_API bool playMusic(const std::string& path, bool loop = true);
MH_API void stopMusic();
MH_API bool musicPlaying();

// Persistent sources. SourceId 0 is invalid; destroySource(0) is a no-op.
// Soft SHARED only — never static-link Soft into the Engine DLL.
using SourceId = std::uint32_t;

struct SourceDesc
{
    std::string clip; // under Content/
    bool loop = false;
    bool spatial = true; // 3D vs 2D
    float volume = 1.f;
    float pitch = 1.f;
    bool mute = false;
    Bus bus = Bus::Sfx;
    float refDistance = 1.f;
    float maxDistance = 50.f;
};

MH_API SourceId createSource(const SourceDesc& desc);
MH_API void destroySource(SourceId id);
MH_API bool playSource(SourceId id);
MH_API void stopSource(SourceId id);
MH_API void pauseSource(SourceId id);
MH_API void setSourceLoop(SourceId id, bool loop);
MH_API void setSourceVolume(SourceId id, float volume);
MH_API void setSourcePitch(SourceId id, float pitch);
MH_API void setSourceMute(SourceId id, bool mute);
MH_API void setSourceSpatial(SourceId id, bool spatial);
MH_API void setSourceBus(SourceId id, Bus bus);
MH_API void setSourceDistances(SourceId id, float refDistance, float maxDistance);
// 3D only; 2D uses AL_SOURCE_RELATIVE + no attenuation.
MH_API void setSourcePosition(SourceId id, const vector3& worldPos);
MH_API bool sourcePlaying(SourceId id);

// How loud the clip is where the source is playing it now: the RMS of a hundredth of a
// second, 0 to 1 (speech is around 0.05 to 0.3). It is the clip's own loudness, not what
// is heard: volume, mute and distance are not in it. 0 when it is not playing.
MH_API float sourceLevel(SourceId id);
// The same for a clip file at a time from its start, with no source and no device.
// 0 past its end and for a file that is not read.
MH_API float clipLevel(const std::string& path, float seconds);

// Sound its caller makes as it goes, such as a video's track (Video.h): 2D, on a bus, with a
// clock of what has been heard. Main thread only, as the rest. Id 0 is invalid and every call
// with it, or with no device, does nothing.
using PcmStreamId = std::uint32_t;
// One or two channels, 8000 to 192000 frames a second.
MH_API PcmStreamId createPcmStream(int channels, int sampleRate, Bus bus = Bus::Music);
MH_API void destroyPcmStream(PcmStreamId id);
// Interleaved samples from -1 to 1, frames * channels of them, played after what came
// before. It starts sounding once a tenth of a second is queued, and again after running
// dry. False for an unknown id or with no device.
MH_API bool pushPcm(PcmStreamId id, const float* samples, int frames);
// Seconds pushed and not yet heard.
MH_API double pcmQueuedSeconds(PcmStreamId id);
// Seconds heard since it was made or last cleared. It does not move while paused, dry, or
// while the device does not play (a browser page nobody has clicked yet).
MH_API double pcmPlayedSeconds(PcmStreamId id);
// Whether what is pushed is heard now: false with no device and, in the browser, until the
// page may play sound. A video then keeps its own time.
MH_API bool pcmLive(PcmStreamId id);
MH_API void setPcmPaused(PcmStreamId id, bool paused);
// 0 to 1, times the bus.
MH_API void setPcmVolume(PcmStreamId id, float volume);
// Drops what is queued and starts the clock again at 0 (a seek, a loop).
MH_API void clearPcm(PcmStreamId id);

} // namespace mh::audio
