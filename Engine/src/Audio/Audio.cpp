#include "MostlyHarmless/Audio.h"

#include "AudioLevel.h"

#include "Audio/AudioStream.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"
#include "Platform.h"

#include <AL/al.h>
#include <AL/alc.h>
// Soft gates EFX / ALC_SOFT_HRTF prototypes behind this (symbols exported from shared Soft).
#ifndef AL_ALEXT_PROTOTYPES
#define AL_ALEXT_PROTOTYPES
#endif
#include <AL/alext.h>
#include <AL/efx.h>
#include <AL/efx-presets.h>

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <filesystem>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

namespace mh
{
void flushPendingSoundSources();
}

namespace mh::audio
{
namespace
{

struct OneShot
{
    ALuint source = 0;
    ALuint buffer = 0;
    ALuint directFilter = 0;
    ALuint sendFilter = 0;
    bool spatial = false;
};

struct PersistentSource
{
    // The clip it plays, as it was asked for: where its loudness is kept (g_levels).
    std::string clip;
    ALuint source = 0;
    ALuint buffer = 0; // shared via g_bufferCache — do not alDeleteBuffers here
    bool spatial = true;
    float volume = 1.f;
    float pitch = 1.f;
    bool mute = false;
    Bus bus = Bus::Sfx;
    float refDistance = 1.f;
    float maxDistance = 50.f;
};

ALCdevice* g_device = nullptr;
ALCcontext* g_context = nullptr;
bool g_ready = false;
std::thread::id g_audioThread;
bool g_audioThreadKnown = false;
std::atomic<int> g_generatedSources{0};
float g_masterGain = 1.f;
float g_musicBusGain = 1.f;
float g_sfxBusGain = 1.f;
bool g_muted = false;
std::vector<OneShot> g_active;
std::unordered_map<SourceId, PersistentSource> g_sources;
std::unordered_map<std::string, ALuint> g_bufferCache;
// How loud each clip is over time (sourceLevel, clipLevel), by the path it was asked for.
std::unordered_map<std::string, std::vector<float>> g_levels;
SourceId g_nextSourceId = 1;

bool g_hrtfWanted = false;
bool g_hrtfActive = false;
bool g_hrtfExt = false;

bool g_efxExt = false;
bool g_reverbEnabled = false;
float g_reverbWet = 0.35f;
ALuint g_reverbEffect = 0;
ALuint g_reverbSlot = 0;

// Occlusion globals (defaults = clear). Applied when creating each playOneShot3D.
float g_occDirectGain = 1.f;
float g_occDirectLF = 1.f;
float g_occSendGain = 1.f;

constexpr float kRefDistance = 1.f;
constexpr float kMaxDistance = 50.f;
constexpr float kRolloff = 1.f;

// A stream its caller fills (createPcmStream): one source and a queue of buffers, each a push.
struct PcmStream
{
    ALuint source = 0;
    ALenum format = AL_FORMAT_STEREO16;
    int channels = 2;
    int rate = 44100;
    Bus bus = Bus::Music;
    float volume = 1.f;
    bool paused = false;
    // Queued buffers in order, with their frames, and buffers ready to fill again.
    std::deque<std::pair<ALuint, int>> queued;
    std::vector<ALuint> spare;
    std::int64_t queuedFrames = 0;
    // Frames of the buffers already heard and taken off the source.
    std::int64_t heardFrames = 0;
};
std::unordered_map<PcmStreamId, PcmStream> g_pcmStreams;
PcmStreamId g_nextPcmId = 1;
// Sounding starts with this much queued, so the first buffers do not run dry at once.
constexpr double kPcmStartSeconds = 0.1;

float clampGain(float gain)
{
    if (!std::isfinite(gain))
    {
        return 0.f;
    }
    return std::clamp(gain, 0.f, 4.f);
}

float clamp01(float v)
{
    if (!std::isfinite(v))
    {
        return 0.f;
    }
    return std::clamp(v, 0.f, 1.f);
}

void clearAlError()
{
    while (alGetError() != AL_NO_ERROR)
    {
    }
}

void applyListenerGain()
{
    if (!g_ready)
    {
        return;
    }
    const float gain = g_muted ? 0.f : g_masterGain;
    alListenerf(AL_GAIN, gain);
}

void destroyOneShot(OneShot& shot)
{
    if (shot.source != 0)
    {
        alSourceStop(shot.source);
        alSourcei(shot.source, AL_BUFFER, 0);
        alSourcei(shot.source, AL_DIRECT_FILTER, AL_FILTER_NULL);
        alSource3i(shot.source, AL_AUXILIARY_SEND_FILTER, AL_EFFECTSLOT_NULL, 0, AL_FILTER_NULL);
        alDeleteSources(1, &shot.source);
        shot.source = 0;
    }
    if (shot.directFilter != 0)
    {
        alDeleteFilters(1, &shot.directFilter);
        shot.directFilter = 0;
    }
    if (shot.sendFilter != 0)
    {
        alDeleteFilters(1, &shot.sendFilter);
        shot.sendFilter = 0;
    }
    if (shot.buffer != 0)
    {
        alDeleteBuffers(1, &shot.buffer);
        shot.buffer = 0;
    }
}

void purgeFinished()
{
    if (!g_ready || g_active.empty())
    {
        return;
    }

    std::vector<OneShot> stillPlaying;
    stillPlaying.reserve(g_active.size());
    for (OneShot& shot : g_active)
    {
        ALint state = AL_STOPPED;
        alGetSourcei(shot.source, AL_SOURCE_STATE, &state);
        if (state == AL_PLAYING || state == AL_INITIAL || state == AL_PAUSED)
        {
            stillPlaying.push_back(shot);
        }
        else
        {
            destroyOneShot(shot);
        }
    }
    g_active.swap(stillPlaying);
}

std::filesystem::path resolveAudioPath(const std::string& path)
{
    return resolveResourcePath(std::filesystem::path(path));
}

bool loadWavPcm(
    const std::filesystem::path& path,
    std::vector<std::uint8_t>& pcm,
    ALenum& format,
    ALsizei& sampleRate)
{
    drwav wav;
    // In the game's pack: decoded from its bytes, which live until the decoder is done.
    std::vector<std::uint8_t> packedBytes;
    const bool fromPack = files::packed(path) && files::read(path, packedBytes);
    const bool opened = fromPack ? drwav_init_memory(&wav, packedBytes.data(), packedBytes.size(), nullptr) != 0
                                 : drwav_init_file(&wav, path.string().c_str(), nullptr) != 0;
    if (!opened)
    {
        return false;
    }

    if (wav.channels == 0 || wav.channels > 2 || wav.sampleRate == 0)
    {
        drwav_uninit(&wav);
        return false;
    }

    const drwav_uint64 frameCount = wav.totalPCMFrameCount;
    if (frameCount == 0 || frameCount > (drwav_uint64)(1u << 28))
    {
        drwav_uninit(&wav);
        return false;
    }

    std::vector<drwav_int16> samples(static_cast<std::size_t>(frameCount * wav.channels));
    const drwav_uint64 framesRead =
        drwav_read_pcm_frames_s16(&wav, frameCount, samples.data());
    const unsigned channels = wav.channels;
    const unsigned rate = static_cast<unsigned>(wav.sampleRate);
    drwav_uninit(&wav);

    if (framesRead == 0)
    {
        return false;
    }

    samples.resize(static_cast<std::size_t>(framesRead * channels));
    format = (channels == 1) ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
    sampleRate = static_cast<ALsizei>(rate);

    pcm.resize(samples.size() * sizeof(drwav_int16));
    std::memcpy(pcm.data(), samples.data(), pcm.size());
    return true;
}

const char* hrtfStatusName(ALCint status)
{
    switch (status)
    {
    case ALC_HRTF_DISABLED_SOFT:
        return "DISABLED";
    case ALC_HRTF_ENABLED_SOFT:
        return "ENABLED";
    case ALC_HRTF_DENIED_SOFT:
        return "DENIED";
    case ALC_HRTF_REQUIRED_SOFT:
        return "REQUIRED";
    case ALC_HRTF_HEADPHONES_DETECTED_SOFT:
        return "HEADPHONES_DETECTED";
    case ALC_HRTF_UNSUPPORTED_FORMAT_SOFT:
        return "UNSUPPORTED_FORMAT";
    default:
        return "UNKNOWN";
    }
}

void logHrtfStatus()
{
    if (!g_device || !g_hrtfExt)
    {
        return;
    }
    ALCint status = ALC_HRTF_DISABLED_SOFT;
    alcGetIntegerv(g_device, ALC_HRTF_STATUS_SOFT, 1, &status);
    ALCint enabled = ALC_FALSE;
    alcGetIntegerv(g_device, ALC_HRTF_SOFT, 1, &enabled);
    g_hrtfActive = (enabled == ALC_TRUE) || (status == ALC_HRTF_ENABLED_SOFT) ||
        (status == ALC_HRTF_HEADPHONES_DETECTED_SOFT) || (status == ALC_HRTF_REQUIRED_SOFT);
    logInfo(
        "mh::audio: HRTF status=%s alc_hrtf=%d active=%s",
        hrtfStatusName(status),
        static_cast<int>(enabled),
        g_hrtfActive ? "yes" : "no");
}

void destroyEfx()
{
    // Delete whenever IDs are non-zero — g_efxExt is only set after full initEfx success,
    // so a partial-gen soft-fail must still free slot/effect.
    clearAlError();
    if (g_reverbSlot != 0)
    {
        alAuxiliaryEffectSloti(g_reverbSlot, AL_EFFECTSLOT_EFFECT, AL_EFFECT_NULL);
        alDeleteAuxiliaryEffectSlots(1, &g_reverbSlot);
        g_reverbSlot = 0;
    }
    if (g_reverbEffect != 0)
    {
        alDeleteEffects(1, &g_reverbEffect);
        g_reverbEffect = 0;
    }
    clearAlError();
    g_efxExt = false;
    g_reverbEnabled = false;
}

bool loadEaxReverbPreset(ALuint effect, const EFXEAXREVERBPROPERTIES& p)
{
    clearAlError();
    alEffecti(effect, AL_EFFECT_TYPE, AL_EFFECT_EAXREVERB);
    if (alGetError() != AL_NO_ERROR)
    {
        alEffecti(effect, AL_EFFECT_TYPE, AL_EFFECT_REVERB);
        if (alGetError() != AL_NO_ERROR)
        {
            return false;
        }
        alEffectf(effect, AL_REVERB_DENSITY, p.flDensity);
        alEffectf(effect, AL_REVERB_DIFFUSION, p.flDiffusion);
        alEffectf(effect, AL_REVERB_GAIN, p.flGain);
        alEffectf(effect, AL_REVERB_GAINHF, p.flGainHF);
        alEffectf(effect, AL_REVERB_DECAY_TIME, p.flDecayTime);
        alEffectf(effect, AL_REVERB_DECAY_HFRATIO, p.flDecayHFRatio);
        alEffectf(effect, AL_REVERB_REFLECTIONS_GAIN, p.flReflectionsGain);
        alEffectf(effect, AL_REVERB_REFLECTIONS_DELAY, p.flReflectionsDelay);
        alEffectf(effect, AL_REVERB_LATE_REVERB_GAIN, p.flLateReverbGain);
        alEffectf(effect, AL_REVERB_LATE_REVERB_DELAY, p.flLateReverbDelay);
        alEffectf(effect, AL_REVERB_AIR_ABSORPTION_GAINHF, p.flAirAbsorptionGainHF);
        alEffectf(effect, AL_REVERB_ROOM_ROLLOFF_FACTOR, p.flRoomRolloffFactor);
        alEffecti(effect, AL_REVERB_DECAY_HFLIMIT, p.iDecayHFLimit);
        return alGetError() == AL_NO_ERROR;
    }

    alEffectf(effect, AL_EAXREVERB_DENSITY, p.flDensity);
    alEffectf(effect, AL_EAXREVERB_DIFFUSION, p.flDiffusion);
    alEffectf(effect, AL_EAXREVERB_GAIN, p.flGain);
    alEffectf(effect, AL_EAXREVERB_GAINHF, p.flGainHF);
    alEffectf(effect, AL_EAXREVERB_GAINLF, p.flGainLF);
    alEffectf(effect, AL_EAXREVERB_DECAY_TIME, p.flDecayTime);
    alEffectf(effect, AL_EAXREVERB_DECAY_HFRATIO, p.flDecayHFRatio);
    alEffectf(effect, AL_EAXREVERB_DECAY_LFRATIO, p.flDecayLFRatio);
    alEffectf(effect, AL_EAXREVERB_REFLECTIONS_GAIN, p.flReflectionsGain);
    alEffectf(effect, AL_EAXREVERB_REFLECTIONS_DELAY, p.flReflectionsDelay);
    alEffectfv(effect, AL_EAXREVERB_REFLECTIONS_PAN, p.flReflectionsPan);
    alEffectf(effect, AL_EAXREVERB_LATE_REVERB_GAIN, p.flLateReverbGain);
    alEffectf(effect, AL_EAXREVERB_LATE_REVERB_DELAY, p.flLateReverbDelay);
    alEffectfv(effect, AL_EAXREVERB_LATE_REVERB_PAN, p.flLateReverbPan);
    alEffectf(effect, AL_EAXREVERB_ECHO_TIME, p.flEchoTime);
    alEffectf(effect, AL_EAXREVERB_ECHO_DEPTH, p.flEchoDepth);
    alEffectf(effect, AL_EAXREVERB_MODULATION_TIME, p.flModulationTime);
    alEffectf(effect, AL_EAXREVERB_MODULATION_DEPTH, p.flModulationDepth);
    alEffectf(effect, AL_EAXREVERB_AIR_ABSORPTION_GAINHF, p.flAirAbsorptionGainHF);
    alEffectf(effect, AL_EAXREVERB_HFREFERENCE, p.flHFReference);
    alEffectf(effect, AL_EAXREVERB_LFREFERENCE, p.flLFReference);
    alEffectf(effect, AL_EAXREVERB_ROOM_ROLLOFF_FACTOR, p.flRoomRolloffFactor);
    alEffecti(effect, AL_EAXREVERB_DECAY_HFLIMIT, p.iDecayHFLimit);
    return alGetError() == AL_NO_ERROR;
}

void applyReverbSlotGain()
{
    if (!g_efxExt || g_reverbSlot == 0)
    {
        return;
    }
    const float gain = g_reverbEnabled ? clamp01(g_reverbWet) : 0.f;
    alAuxiliaryEffectSlotf(g_reverbSlot, AL_EFFECTSLOT_GAIN, gain);
}

bool initEfx()
{
    destroyEfx();

    if (!g_device || !alcIsExtensionPresent(g_device, "ALC_EXT_EFX"))
    {
        logInfo("mh::audio: ALC_EXT_EFX unavailable; reverb/occlusion filters no-op");
        return false;
    }

    clearAlError();
    alGenEffects(1, &g_reverbEffect);
    alGenAuxiliaryEffectSlots(1, &g_reverbSlot);
    if (g_reverbEffect == 0 || g_reverbSlot == 0 || alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: failed to gen EFX effect/slot");
        destroyEfx();
        return false;
    }

    const EFXEAXREVERBPROPERTIES preset = EFX_REVERB_PRESET_GENERIC;
    if (!loadEaxReverbPreset(g_reverbEffect, preset))
    {
        logError("mh::audio: failed to load reverb preset");
        destroyEfx();
        return false;
    }

    alAuxiliaryEffectSloti(g_reverbSlot, AL_EFFECTSLOT_EFFECT, static_cast<ALint>(g_reverbEffect));
    alAuxiliaryEffectSlotf(g_reverbSlot, AL_EFFECTSLOT_GAIN, 0.f);
    if (alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: failed to bind reverb to slot");
        destroyEfx();
        return false;
    }

    g_efxExt = true;
    g_reverbEnabled = false;
    logInfo("mh::audio: EFX reverb ready (preset GENERIC)");
    return true;
}

void attachSpatialEffects(OneShot& shot)
{
    if (!g_efxExt || shot.source == 0)
    {
        return;
    }

    clearAlError();

    // Direct-path low-pass from occlusion globals at create time (not live on already-playing sources).
    ALuint filter = 0;
    alGenFilters(1, &filter);
    {
        const ALenum genErr = alGetError();
        if (filter == 0 || genErr != AL_NO_ERROR)
        {
            if (filter != 0)
            {
                alDeleteFilters(1, &filter);
            }
            clearAlError();
        }
        else
        {
            alFilteri(filter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
            alFilterf(filter, AL_LOWPASS_GAIN, clamp01(g_occDirectGain));
            alFilterf(filter, AL_LOWPASS_GAINHF, clamp01(g_occDirectLF));
            alSourcei(shot.source, AL_DIRECT_FILTER, static_cast<ALint>(filter));
            if (alGetError() == AL_NO_ERROR)
            {
                shot.directFilter = filter;
            }
            else
            {
                alDeleteFilters(1, &filter);
                clearAlError();
            }
        }
    }

    if (!g_reverbEnabled || g_reverbSlot == 0 || g_occSendGain <= 0.001f)
    {
        clearAlError();
        return;
    }

    ALint sendFilterId = AL_FILTER_NULL;
    if (g_occSendGain < 0.999f)
    {
        ALuint sendFilter = 0;
        alGenFilters(1, &sendFilter);
        const ALenum genErr = alGetError();
        if (sendFilter == 0 || genErr != AL_NO_ERROR)
        {
            if (sendFilter != 0)
            {
                alDeleteFilters(1, &sendFilter);
            }
            clearAlError();
        }
        else
        {
            alFilteri(sendFilter, AL_FILTER_TYPE, AL_FILTER_LOWPASS);
            alFilterf(sendFilter, AL_LOWPASS_GAIN, clamp01(g_occSendGain));
            alFilterf(sendFilter, AL_LOWPASS_GAINHF, 1.f);
            if (alGetError() != AL_NO_ERROR)
            {
                alDeleteFilters(1, &sendFilter);
                clearAlError();
            }
            else
            {
                sendFilterId = static_cast<ALint>(sendFilter);
                shot.sendFilter = sendFilter;
            }
        }
    }

    alSource3i(
        shot.source,
        AL_AUXILIARY_SEND_FILTER,
        static_cast<ALint>(g_reverbSlot),
        0,
        sendFilterId);
    if (alGetError() != AL_NO_ERROR)
    {
        if (shot.sendFilter != 0)
        {
            alDeleteFilters(1, &shot.sendFilter);
            shot.sendFilter = 0;
        }
        clearAlError();
    }
}


float busFactor(Bus bus)
{
    switch (bus)
    {
    case Bus::Master:
        // Master already drives listener gain — avoid double-applying.
        return 1.f;
    case Bus::Music:
        return g_musicBusGain;
    case Bus::Sfx:
        return g_sfxBusGain;
    }
    return 1.f;
}

void applyPersistentGain(PersistentSource& src)
{
    if (src.source == 0)
    {
        return;
    }
    const float gain = src.mute ? 0.f : clampGain(src.volume) * busFactor(src.bus);
    alSourcef(src.source, AL_GAIN, gain);
}

void applyPersistentSpatial(PersistentSource& src)
{
    if (src.source == 0)
    {
        return;
    }
    if (src.spatial)
    {
        alSourcei(src.source, AL_SOURCE_RELATIVE, AL_FALSE);
        alSourcef(src.source, AL_REFERENCE_DISTANCE, src.refDistance);
        alSourcef(src.source, AL_MAX_DISTANCE, src.maxDistance);
        alSourcef(src.source, AL_ROLLOFF_FACTOR, kRolloff);
    }
    else
    {
        alSourcei(src.source, AL_SOURCE_RELATIVE, AL_TRUE);
        alSource3f(src.source, AL_POSITION, 0.f, 0.f, 0.f);
        alSourcef(src.source, AL_ROLLOFF_FACTOR, 0.f);
        alSourcef(src.source, AL_REFERENCE_DISTANCE, 1.f);
        alSourcef(src.source, AL_MAX_DISTANCE, 50.f);
    }
}

void applyPcmGain(PcmStream& stream)
{
    if (stream.source != 0)
    {
        alSourcef(stream.source, AL_GAIN, clampGain(stream.volume) * busFactor(stream.bus));
    }
}

void refreshBusSources(Bus bus)
{
    for (auto& entry : g_sources)
    {
        PersistentSource& src = entry.second;
        if (src.bus == bus || bus == Bus::Master)
        {
            applyPersistentGain(src);
        }
    }
    for (auto& entry : g_pcmStreams)
    {
        if (entry.second.bus == bus || bus == Bus::Master)
        {
            applyPcmGain(entry.second);
        }
    }
}

// Takes the buffers the source has played off it, counting their frames as heard.
void reclaimPcm(PcmStream& stream)
{
    ALint processed = 0;
    alGetSourcei(stream.source, AL_BUFFERS_PROCESSED, &processed);
    while (processed-- > 0 && !stream.queued.empty())
    {
        ALuint buffer = 0;
        alSourceUnqueueBuffers(stream.source, 1, &buffer);
        const auto front = stream.queued.front();
        stream.queued.pop_front();
        stream.heardFrames += front.second;
        stream.queuedFrames -= front.second;
        stream.spare.push_back(buffer != 0 ? buffer : front.first);
    }
}

// Sounds again once enough is queued: at the start, and after the queue ran dry.
void resumePcmIfReady(PcmStream& stream)
{
    if (stream.paused || stream.queued.empty())
    {
        return;
    }
    ALint state = AL_STOPPED;
    alGetSourcei(stream.source, AL_SOURCE_STATE, &state);
    if (state != AL_PLAYING && static_cast<double>(stream.queuedFrames) >= kPcmStartSeconds * stream.rate)
    {
        alSourcePlay(stream.source);
    }
}

void destroyPcm(PcmStream& stream)
{
    if (stream.source != 0)
    {
        alSourceStop(stream.source);
        alSourcei(stream.source, AL_BUFFER, 0);
        alDeleteSources(1, &stream.source);
        g_generatedSources.fetch_sub(1);
        stream.source = 0;
    }
    for (const auto& entry : stream.queued)
    {
        alDeleteBuffers(1, &entry.first);
    }
    if (!stream.spare.empty())
    {
        alDeleteBuffers(static_cast<ALsizei>(stream.spare.size()), stream.spare.data());
    }
    stream.queued.clear();
    stream.spare.clear();
}

std::vector<float> levelsOf(const std::vector<std::uint8_t>& pcm, ALenum format, ALsizei sampleRate)
{
    const int channels = format == AL_FORMAT_STEREO16 ? 2 : 1;
    std::vector<drwav_int16> samples(pcm.size() / sizeof(drwav_int16));
    std::memcpy(samples.data(), pcm.data(), samples.size() * sizeof(drwav_int16));
    return detail::levelEnvelope(
        samples.data(), samples.size() / static_cast<std::size_t>(channels), channels, static_cast<int>(sampleRate), 32768.f);
}

ALuint acquireCachedBuffer(const std::string& clipPath, const std::filesystem::path& resolved)
{
    const auto cached = g_bufferCache.find(clipPath);
    if (cached != g_bufferCache.end() && cached->second != 0)
    {
        return cached->second;
    }

    std::vector<std::uint8_t> pcm;
    ALenum format = AL_FORMAT_MONO16;
    ALsizei sampleRate = 0;
    if (!loadWavPcm(resolved, pcm, format, sampleRate))
    {
        return 0;
    }

    clearAlError();
    ALuint buffer = 0;
    alGenBuffers(1, &buffer);
    if (buffer == 0 || alGetError() != AL_NO_ERROR)
    {
        if (buffer != 0)
        {
            alDeleteBuffers(1, &buffer);
        }
        return 0;
    }

    alBufferData(buffer, format, pcm.data(), static_cast<ALsizei>(pcm.size()), sampleRate);
    if (alGetError() != AL_NO_ERROR)
    {
        alDeleteBuffers(1, &buffer);
        return 0;
    }

    g_levels[clipPath] = levelsOf(pcm, format, sampleRate);
    g_bufferCache[clipPath] = buffer;
    return buffer;
}

void clearBufferCache()
{
    for (auto& entry : g_bufferCache)
    {
        if (entry.second != 0)
        {
            alDeleteBuffers(1, &entry.second);
            entry.second = 0;
        }
    }
    g_bufferCache.clear();
    g_levels.clear();
}

void destroyPersistent(PersistentSource& src)
{
    if (src.source != 0)
    {
        alSourceStop(src.source);
        alSourcei(src.source, AL_BUFFER, 0);
        alDeleteSources(1, &src.source);
        src.source = 0;
    }
    // Buffer lives in g_bufferCache.
    src.buffer = 0;
}

bool createBufferAndSource(
    const std::vector<std::uint8_t>& pcm,
    ALenum format,
    ALsizei sampleRate,
    ALuint& outBuffer,
    ALuint& outSource)
{
    outBuffer = 0;
    outSource = 0;
    clearAlError();
    alGenBuffers(1, &outBuffer);
    alGenSources(1, &outSource);
    if (outBuffer == 0 || outSource == 0)
    {
        logError("mh::audio: alGenBuffers/Sources failed");
        if (outSource != 0)
        {
            alDeleteSources(1, &outSource);
            outSource = 0;
        }
        if (outBuffer != 0)
        {
            alDeleteBuffers(1, &outBuffer);
            outBuffer = 0;
        }
        return false;
    }

    alBufferData(outBuffer, format, pcm.data(), static_cast<ALsizei>(pcm.size()), sampleRate);
    if (alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: alBufferData failed");
        alDeleteSources(1, &outSource);
        alDeleteBuffers(1, &outBuffer);
        outSource = 0;
        outBuffer = 0;
        return false;
    }

    alSourcei(outSource, AL_BUFFER, static_cast<ALint>(outBuffer));
    return true;
}

} // namespace

bool onAudioThread()
{
    return g_audioThreadKnown && std::this_thread::get_id() == g_audioThread;
}

int persistentSourceCount()
{
    return static_cast<int>(g_sources.size());
}

int generatedSourceCount()
{
    return g_generatedSources.load();
}

bool init()
{
    g_audioThread = std::this_thread::get_id();
    g_audioThreadKnown = true;
    if (g_ready)
    {
        return true;
    }

    g_device = alcOpenDevice(nullptr);
    if (!g_device)
    {
        logError("mh::audio: alcOpenDevice failed (no audio device)");
        return false;
    }

    g_hrtfExt = alcIsExtensionPresent(g_device, "ALC_SOFT_HRTF") == ALC_TRUE;

    // Request auxiliary sends for EFX when creating the context.
    const ALCint attrs[] = {
        ALC_MAX_AUXILIARY_SENDS, 4,
        0};
    g_context = alcCreateContext(g_device, attrs);
    if (!g_context)
    {
        // Retry without attrs (some devices reject unknown attrs).
        g_context = alcCreateContext(g_device, nullptr);
    }
    if (!g_context || alcMakeContextCurrent(g_context) == ALC_FALSE)
    {
        logError("mh::audio: failed to create/make ALC context");
        if (g_context)
        {
            alcDestroyContext(g_context);
            g_context = nullptr;
        }
        alcCloseDevice(g_device);
        g_device = nullptr;
        return false;
    }

    g_ready = true;
    applyListenerGain();
    detail::musicApplySourceGain(g_musicBusGain);
    initEfx();

    if (g_hrtfExt)
    {
        logInfo("mh::audio: ALC_SOFT_HRTF available");
        logHrtfStatus();
    }
    else
    {
        logInfo("mh::audio: ALC_SOFT_HRTF unavailable; setHrtfEnabled will soft-fail");
    }

    logInfo("mh::audio: OpenAL Soft ready (%s)", alGetString(AL_VERSION));
    return true;
}

void shutdown()
{
    if (!g_device && !g_context && !g_ready && g_active.empty() && !musicPlaying())
    {
        return;
    }

    if (g_context)
    {
        alcMakeContextCurrent(g_context);
    }

    detail::musicShutdown();

    for (OneShot& shot : g_active)
    {
        destroyOneShot(shot);
    }
    g_active.clear();

    for (auto& entry : g_sources)
    {
        destroyPersistent(entry.second);
    }
    g_sources.clear();
    for (auto& entry : g_pcmStreams)
    {
        destroyPcm(entry.second);
    }
    g_pcmStreams.clear();
    clearBufferCache();

    destroyEfx();

    if (g_context)
    {
        alcMakeContextCurrent(nullptr);
        alcDestroyContext(g_context);
        g_context = nullptr;
    }
    if (g_device)
    {
        alcCloseDevice(g_device);
        g_device = nullptr;
    }

    g_ready = false;
    g_hrtfExt = false;
    g_hrtfActive = false;
    g_hrtfWanted = false;
}

bool ready()
{
    return g_ready;
}

void update()
{
    // Off-thread loads queue Sound sources. Create them before any OpenAL use.
    mh::flushPendingSoundSources();
    if (!g_ready)
    {
        return;
    }
    purgeFinished();
    detail::musicUpdate();
    for (auto& entry : g_pcmStreams)
    {
        reclaimPcm(entry.second);
        resumePcmIfReady(entry.second);
    }
}

void setMasterGain(float gain)
{
    g_masterGain = clampGain(gain);
    applyListenerGain();
}

void setMuted(bool muted)
{
    g_muted = muted;
    applyListenerGain();
}

void setBusGain(Bus bus, float gain)
{
    const float g = clampGain(gain);
    switch (bus)
    {
    case Bus::Master:
        setMasterGain(g);
        break;
    case Bus::Music:
        g_musicBusGain = g;
        detail::musicApplySourceGain(g_musicBusGain);
        refreshBusSources(Bus::Music);
        break;
    case Bus::Sfx:
        g_sfxBusGain = g;
        // Live one-shots keep their start gain; future playOneShot uses new bus gain.
        // Persistent sources update live.
        refreshBusSources(Bus::Sfx);
        break;
    }
}

float busGain(Bus bus)
{
    switch (bus)
    {
    case Bus::Master:
        return g_masterGain;
    case Bus::Music:
        return g_musicBusGain;
    case Bus::Sfx:
        return g_sfxBusGain;
    }
    return 1.f;
}

void setListener(const ListenerPose& pose)
{
    if (!g_ready)
    {
        return;
    }

    vector3 forward = pose.forward;
    vector3 up = pose.up;
    if (forward.lengthSquared() < 1.0e-12f)
    {
        forward = {0.f, 0.f, -1.f};
    }
    else
    {
        forward = forward.normalized();
    }
    if (up.lengthSquared() < 1.0e-12f)
    {
        up = {0.f, 1.f, 0.f};
    }
    else
    {
        up = up.normalized();
    }

    alListener3f(AL_POSITION, pose.position.x, pose.position.y, pose.position.z);
    const ALfloat orientation[6] = {
        forward.x, forward.y, forward.z,
        up.x, up.y, up.z};
    alListenerfv(AL_ORIENTATION, orientation);
}

bool playOneShot(const std::string& path)
{
    if (!g_ready)
    {
        logInfo("mh::audio: playOneShot skipped (not ready): %s", path.c_str());
        return false;
    }

    purgeFinished();

    const std::filesystem::path resolved = resolveAudioPath(path);
    std::error_code ec;
    if (!files::exists(resolved))
    {
        logError("mh::audio: missing file: %s (resolved %s)", path.c_str(), resolved.string().c_str());
        return false;
    }

    std::vector<std::uint8_t> pcm;
    ALenum format = AL_FORMAT_MONO16;
    ALsizei sampleRate = 0;
    if (!loadWavPcm(resolved, pcm, format, sampleRate))
    {
        logError("mh::audio: failed to decode WAV: %s", resolved.string().c_str());
        return false;
    }

    ALuint buffer = 0;
    ALuint source = 0;
    if (!createBufferAndSource(pcm, format, sampleRate, buffer, source))
    {
        logError("mh::audio: playOneShot buffer/source failed for %s", resolved.string().c_str());
        return false;
    }

    // 2D / UI: relative at origin, no spatialize.
    alSourcei(source, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(source, AL_POSITION, 0.f, 0.f, 0.f);
    alSourcef(source, AL_ROLLOFF_FACTOR, 0.f);
    alSourcef(source, AL_GAIN, g_sfxBusGain);
    alSourcePlay(source);
    if (alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: alSourcePlay failed for %s", resolved.string().c_str());
        OneShot tmp{source, buffer, 0, 0, false};
        destroyOneShot(tmp);
        return false;
    }

    g_active.push_back(OneShot{source, buffer, 0, 0, false});
    return true;
}

bool playOneShot3D(const std::string& path, const vector3& worldPos)
{
    if (!g_ready)
    {
        logInfo("mh::audio: playOneShot3D skipped (not ready): %s", path.c_str());
        return false;
    }

    purgeFinished();

    const std::filesystem::path resolved = resolveAudioPath(path);
    std::error_code ec;
    if (!files::exists(resolved))
    {
        logError("mh::audio: missing file: %s (resolved %s)", path.c_str(), resolved.string().c_str());
        return false;
    }

    std::vector<std::uint8_t> pcm;
    ALenum format = AL_FORMAT_MONO16;
    ALsizei sampleRate = 0;
    if (!loadWavPcm(resolved, pcm, format, sampleRate))
    {
        logError("mh::audio: failed to decode WAV: %s", resolved.string().c_str());
        return false;
    }

    if (format == AL_FORMAT_STEREO16)
    {
        logInfo(
            "mh::audio: playOneShot3D stereo WAV %s — Soft spatialize is weaker; prefer mono",
            resolved.string().c_str());
    }

    ALuint buffer = 0;
    ALuint source = 0;
    if (!createBufferAndSource(pcm, format, sampleRate, buffer, source))
    {
        logError("mh::audio: playOneShot3D buffer/source failed for %s", resolved.string().c_str());
        return false;
    }

    alSourcei(source, AL_SOURCE_RELATIVE, AL_FALSE);
    alSource3f(source, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
    alSourcef(source, AL_REFERENCE_DISTANCE, kRefDistance);
    alSourcef(source, AL_MAX_DISTANCE, kMaxDistance);
    alSourcef(source, AL_ROLLOFF_FACTOR, kRolloff);
    alSourcef(source, AL_GAIN, g_sfxBusGain);
    alSourcei(source, AL_LOOPING, AL_FALSE);

    OneShot shot{source, buffer, 0, 0, true};
    attachSpatialEffects(shot);

    alSourcePlay(shot.source);
    if (alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: alSourcePlay (3D) failed for %s", resolved.string().c_str());
        destroyOneShot(shot);
        return false;
    }

    g_active.push_back(shot);
    return true;
}

bool setHrtfEnabled(bool enabled)
{
    if (!g_ready || !g_device)
    {
        logInfo("mh::audio: setHrtfEnabled skipped (not ready)");
        return false;
    }
    if (!g_hrtfExt)
    {
        logInfo("mh::audio: setHrtfEnabled soft-fail (ALC_SOFT_HRTF missing)");
        return false;
    }

    auto* resetDevice = reinterpret_cast<LPALCRESETDEVICESOFT>(
        alcGetProcAddress(g_device, "alcResetDeviceSOFT"));
    if (!resetDevice)
    {
        // Linked Soft may export the symbol directly.
        resetDevice = &alcResetDeviceSOFT;
    }

    ALCint numHrtf = 0;
    alcGetIntegerv(g_device, ALC_NUM_HRTF_SPECIFIERS_SOFT, 1, &numHrtf);

    const ALCint attrsOn[] = {
        ALC_HRTF_SOFT, ALC_TRUE,
        ALC_HRTF_ID_SOFT, 0,
        0};
    const ALCint attrsOff[] = {
        ALC_HRTF_SOFT, ALC_FALSE,
        0};

    const ALCint* attrs = enabled ? attrsOn : attrsOff;
    if (enabled && numHrtf <= 0)
    {
        // Still request enable; Soft may use built-in default without enumerated list.
        logInfo("mh::audio: ALC_NUM_HRTF_SPECIFIERS_SOFT=%d (requesting enable anyway)", numHrtf);
    }

    if (resetDevice(g_device, attrs) != ALC_TRUE)
    {
        logError("mh::audio: alcResetDeviceSOFT failed (HRTF %s)", enabled ? "on" : "off");
        logHrtfStatus();
        return false;
    }

    g_hrtfWanted = enabled;
    // Soft keeps the context across reset; re-apply listener / EFX / music gains.
    applyListenerGain();
    applyReverbSlotGain();
    detail::musicApplySourceGain(g_musicBusGain);
    logHrtfStatus();

    if (enabled && !g_hrtfActive)
    {
        logInfo("mh::audio: HRTF requested but not active after reset");
        return false;
    }
    return g_hrtfActive == enabled || (!enabled && !g_hrtfActive);
}

bool hrtfEnabled()
{
    return g_hrtfActive;
}

bool setReverbEnabled(bool enabled)
{
    if (!g_ready)
    {
        return false;
    }
    if (!g_efxExt || g_reverbSlot == 0)
    {
        logInfo("mh::audio: setReverbEnabled no-op (EFX unavailable)");
        return false;
    }
    g_reverbEnabled = enabled;
    applyReverbSlotGain();
    logInfo("mh::audio: reverb %s (wet=%.2f)", enabled ? "on" : "off", g_reverbWet);
    return true;
}

bool reverbEnabled()
{
    return g_reverbEnabled && g_efxExt;
}

void setReverbWet(float wet)
{
    g_reverbWet = clamp01(wet);
    applyReverbSlotGain();
}

void setOcclusionParams(float directGain, float directLF, float sendGain)
{
    g_occDirectGain = clamp01(directGain);
    g_occDirectLF = clamp01(directLF);
    g_occSendGain = clamp01(sendGain);
}


SourceId createSource(const SourceDesc& desc)
{
    if (!g_ready)
    {
        logInfo("mh::audio: createSource skipped (not ready): %s", desc.clip.c_str());
        return 0;
    }
    if (desc.clip.empty())
    {
        logInfo("mh::audio: createSource skipped (empty clip)");
        return 0;
    }

    const std::filesystem::path resolved = resolveAudioPath(desc.clip);
    std::error_code ec;
    if (!files::exists(resolved))
    {
        logError("mh::audio: createSource missing file: %s (resolved %s)", desc.clip.c_str(), resolved.string().c_str());
        return 0;
    }

    const ALuint buffer = acquireCachedBuffer(desc.clip, resolved);
    if (buffer == 0)
    {
        logError("mh::audio: createSource failed to decode/cache WAV: %s", resolved.string().c_str());
        return 0;
    }

    clearAlError();
    ALuint source = 0;
    g_generatedSources.fetch_add(1);
    alGenSources(1, &source);
    if (source == 0 || alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: createSource alGenSources failed for %s", resolved.string().c_str());
        if (source != 0)
        {
            alDeleteSources(1, &source);
        }
        return 0;
    }

    alSourcei(source, AL_BUFFER, static_cast<ALint>(buffer));
    alSourcei(source, AL_LOOPING, desc.loop ? AL_TRUE : AL_FALSE);
    alSourcef(source, AL_PITCH, std::isfinite(desc.pitch) ? std::max(0.001f, desc.pitch) : 1.f);

    PersistentSource src;
    src.clip = desc.clip;
    src.source = source;
    src.buffer = buffer;
    src.spatial = desc.spatial;
    src.volume = desc.volume;
    src.pitch = std::isfinite(desc.pitch) ? std::max(0.001f, desc.pitch) : 1.f;
    src.mute = desc.mute;
    src.bus = desc.bus;
    src.refDistance = std::isfinite(desc.refDistance) ? std::max(0.001f, desc.refDistance) : kRefDistance;
    src.maxDistance = std::isfinite(desc.maxDistance) ? std::max(src.refDistance, desc.maxDistance) : kMaxDistance;

    applyPersistentSpatial(src);
    applyPersistentGain(src);

    const SourceId id = g_nextSourceId++;
    if (g_nextSourceId == 0)
    {
        g_nextSourceId = 1;
    }
    g_sources.emplace(id, src);
    return id;
}

void destroySource(SourceId id)
{
    if (id == 0)
    {
        return;
    }
    const auto it = g_sources.find(id);
    if (it == g_sources.end())
    {
        return;
    }
    destroyPersistent(it->second);
    g_sources.erase(it);
}

bool playSource(SourceId id)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return false;
    }
    clearAlError();
    alSourcePlay(it->second.source);
    if (alGetError() != AL_NO_ERROR)
    {
        logError("mh::audio: playSource failed (id=%u)", static_cast<unsigned>(id));
        return false;
    }
    return true;
}

void stopSource(SourceId id)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return;
    }
    alSourceStop(it->second.source);
    alSourceRewind(it->second.source);
}

void pauseSource(SourceId id)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return;
    }
    alSourcePause(it->second.source);
}

void setSourceLoop(SourceId id, bool loop)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return;
    }
    alSourcei(it->second.source, AL_LOOPING, loop ? AL_TRUE : AL_FALSE);
}

void setSourceVolume(SourceId id, float volume)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end())
    {
        return;
    }
    it->second.volume = volume;
    applyPersistentGain(it->second);
}

void setSourcePitch(SourceId id, float pitch)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return;
    }
    it->second.pitch = std::isfinite(pitch) ? std::max(0.001f, pitch) : 1.f;
    alSourcef(it->second.source, AL_PITCH, it->second.pitch);
}

void setSourceMute(SourceId id, bool mute)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end())
    {
        return;
    }
    it->second.mute = mute;
    applyPersistentGain(it->second);
}

void setSourceSpatial(SourceId id, bool spatial)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end())
    {
        return;
    }
    it->second.spatial = spatial;
    applyPersistentSpatial(it->second);
}

void setSourceBus(SourceId id, Bus bus)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end())
    {
        return;
    }
    it->second.bus = bus;
    applyPersistentGain(it->second);
}

void setSourceDistances(SourceId id, float refDistance, float maxDistance)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end())
    {
        return;
    }
    it->second.refDistance = std::isfinite(refDistance) ? std::max(0.001f, refDistance) : kRefDistance;
    it->second.maxDistance =
        std::isfinite(maxDistance) ? std::max(it->second.refDistance, maxDistance) : kMaxDistance;
    if (it->second.spatial && it->second.source != 0)
    {
        alSourcef(it->second.source, AL_REFERENCE_DISTANCE, it->second.refDistance);
        alSourcef(it->second.source, AL_MAX_DISTANCE, it->second.maxDistance);
    }
}

void setSourcePosition(SourceId id, const vector3& worldPos)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0 || !it->second.spatial)
    {
        return;
    }
    alSource3f(it->second.source, AL_POSITION, worldPos.x, worldPos.y, worldPos.z);
}

bool sourcePlaying(SourceId id)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return false;
    }
    ALint state = AL_STOPPED;
    alGetSourcei(it->second.source, AL_SOURCE_STATE, &state);
    return state == AL_PLAYING;
}

float sourceLevel(SourceId id)
{
    const auto it = g_sources.find(id);
    if (it == g_sources.end() || it->second.source == 0)
    {
        return 0.f;
    }
    ALint state = AL_STOPPED;
    alGetSourcei(it->second.source, AL_SOURCE_STATE, &state);
    if (state != AL_PLAYING)
    {
        return 0.f;
    }
    const auto levels = g_levels.find(it->second.clip);
    if (levels == g_levels.end())
    {
        return 0.f;
    }
    ALfloat seconds = 0.f;
    alGetSourcef(it->second.source, AL_SEC_OFFSET, &seconds);
    return detail::levelAt(levels->second, seconds);
}

float clipLevel(const std::string& path, float seconds)
{
    auto levels = g_levels.find(path);
    if (levels == g_levels.end())
    {
        std::vector<std::uint8_t> pcm;
        ALenum format = AL_FORMAT_MONO16;
        ALsizei sampleRate = 0;
        if (!loadWavPcm(resolveAudioPath(path), pcm, format, sampleRate))
        {
            return 0.f;
        }
        levels = g_levels.emplace(path, levelsOf(pcm, format, sampleRate)).first;
    }
    return detail::levelAt(levels->second, seconds);
}

PcmStreamId createPcmStream(int channels, int sampleRate, Bus bus)
{
    if (!g_ready || channels < 1 || channels > 2 || sampleRate < 8000 || sampleRate > 192000)
    {
        return 0;
    }
    clearAlError();
    PcmStream stream;
    alGenSources(1, &stream.source);
    if (alGetError() != AL_NO_ERROR || stream.source == 0)
    {
        logError("Audio: no source for a sound stream");
        return 0;
    }
    g_generatedSources.fetch_add(1);
    stream.channels = channels;
    stream.rate = sampleRate;
    stream.format = channels == 1 ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
    stream.bus = bus;
    alSourcei(stream.source, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(stream.source, AL_POSITION, 0.f, 0.f, 0.f);
    alSourcef(stream.source, AL_ROLLOFF_FACTOR, 0.f);
    alSourcei(stream.source, AL_LOOPING, AL_FALSE);
    applyPcmGain(stream);
    const PcmStreamId id = g_nextPcmId++;
    g_pcmStreams.emplace(id, std::move(stream));
    return id;
}

void destroyPcmStream(PcmStreamId id)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end())
    {
        return;
    }
    destroyPcm(it->second);
    g_pcmStreams.erase(it);
}

bool pushPcm(PcmStreamId id, const float* samples, int frames)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end() || !samples || frames <= 0)
    {
        return false;
    }
    PcmStream& stream = it->second;
    reclaimPcm(stream);
    const std::size_t count = static_cast<std::size_t>(frames) * static_cast<std::size_t>(stream.channels);
    std::vector<std::int16_t> pcm(count);
    for (std::size_t i = 0; i < count; ++i)
    {
        const float s = std::clamp(samples[i], -1.f, 1.f);
        pcm[i] = static_cast<std::int16_t>(std::lround(s * 32767.f));
    }
    ALuint buffer = 0;
    if (!stream.spare.empty())
    {
        buffer = stream.spare.back();
        stream.spare.pop_back();
    }
    else
    {
        alGenBuffers(1, &buffer);
    }
    clearAlError();
    alBufferData(
        buffer,
        stream.format,
        pcm.data(),
        static_cast<ALsizei>(count * sizeof(std::int16_t)),
        static_cast<ALsizei>(stream.rate));
    alSourceQueueBuffers(stream.source, 1, &buffer);
    if (alGetError() != AL_NO_ERROR)
    {
        stream.spare.push_back(buffer);
        return false;
    }
    stream.queued.emplace_back(buffer, frames);
    stream.queuedFrames += frames;
    resumePcmIfReady(stream);
    return true;
}

double pcmQueuedSeconds(PcmStreamId id)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end())
    {
        return 0.0;
    }
    PcmStream& stream = it->second;
    reclaimPcm(stream);
    ALint offset = 0;
    alGetSourcei(stream.source, AL_SAMPLE_OFFSET, &offset);
    return static_cast<double>(std::max<std::int64_t>(0, stream.queuedFrames - offset)) / stream.rate;
}

double pcmPlayedSeconds(PcmStreamId id)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end())
    {
        return 0.0;
    }
    PcmStream& stream = it->second;
    reclaimPcm(stream);
    ALint offset = 0;
    if (!stream.queued.empty())
    {
        alGetSourcei(stream.source, AL_SAMPLE_OFFSET, &offset);
    }
    return static_cast<double>(stream.heardFrames + offset) / stream.rate;
}

bool pcmLive(PcmStreamId id)
{
    return g_ready && g_pcmStreams.count(id) != 0;
}

void setPcmPaused(PcmStreamId id, bool paused)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end() || it->second.paused == paused)
    {
        return;
    }
    PcmStream& stream = it->second;
    stream.paused = paused;
    if (paused)
    {
        alSourcePause(stream.source);
    }
    else
    {
        ALint state = AL_STOPPED;
        alGetSourcei(stream.source, AL_SOURCE_STATE, &state);
        if (state == AL_PAUSED)
        {
            alSourcePlay(stream.source);
        }
        resumePcmIfReady(stream);
    }
}

void setPcmVolume(PcmStreamId id, float volume)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end())
    {
        return;
    }
    it->second.volume = std::clamp(volume, 0.f, 1.f);
    applyPcmGain(it->second);
}

void clearPcm(PcmStreamId id)
{
    const auto it = g_pcmStreams.find(id);
    if (it == g_pcmStreams.end())
    {
        return;
    }
    PcmStream& stream = it->second;
    // A stopped source has played every buffer it holds: they all come off.
    alSourceStop(stream.source);
    reclaimPcm(stream);
    alSourcei(stream.source, AL_BUFFER, 0);
    for (const auto& entry : stream.queued)
    {
        stream.spare.push_back(entry.first);
    }
    stream.queued.clear();
    stream.queuedFrames = 0;
    stream.heardFrames = 0;
}


} // namespace mh::audio
