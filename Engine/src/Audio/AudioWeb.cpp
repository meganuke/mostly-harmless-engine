#include "MostlyHarmless/Audio.h"

#include "AudioLevel.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"

#include <emscripten.h>

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <string>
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

struct Clip
{
    int channels = 0;
    int rate = 0;
    int frames = 0;
    int bufferId = 0;
    std::vector<float> samples;
    // How loud it is over time (sourceLevel).
    std::vector<float> levels;
};

struct LiveSource
{
    SourceDesc desc;
    vector3 position{0.f, 0.f, 0.f};
    int sourceId = 0;
    bool playing = false;
    // When it started, in emscripten_get_now's milliseconds: the browser does not say
    // where a source is, so sourceLevel works it out from the clock.
    double startedMs = 0.0;
};

bool g_ready = false;
bool g_muted = false;
bool g_hrtf = false;
float g_master = 1.f;
float g_music = 1.f;
float g_sfx = 1.f;
float g_directGain = 1.f;
float g_directLf = 1.f;
float g_sendGain = 1.f;
int g_musicSource = 0;
SourceId g_nextId = 1;
std::unordered_map<std::string, Clip> g_clips;
std::unordered_map<SourceId, LiveSource> g_sources;

EM_JS(int, mhAudioEnsureJs, (), {
    if (Module.mhAudio)
    {
        return 1;
    }
    var Ctx = window.AudioContext || window.webkitAudioContext;
    if (!Ctx)
    {
        return 0;
    }
    var ctx = new Ctx();
    var master = ctx.createGain();
    var music = ctx.createGain();
    var sfx = ctx.createGain();
    music.connect(master);
    sfx.connect(master);
    master.connect(ctx.destination);
    if (ctx.listener && ctx.listener.forwardX)
    {
        ctx.listener.forwardX.value = 0;
        ctx.listener.forwardY.value = 0;
        ctx.listener.forwardZ.value = -1;
        ctx.listener.upX.value = 0;
        ctx.listener.upY.value = 1;
        ctx.listener.upZ.value = 0;
    }
    Module.mhAudio = {
        ctx : ctx,
        master : master,
        music : music,
        sfx : sfx,
        buffers : {},
        sources : {},
        next : 1,
        hrtf : false
    };
    return 1;
});

EM_JS(void, mhAudioResumeJs, (), {
    var audio = Module.mhAudio;
    if (!audio || !Module.mhAudioUnlock)
    {
        return;
    }
    if (audio.ctx.state === "suspended")
    {
        audio.ctx.resume();
    }
});

EM_JS(void, mhAudioGainsJs, (float master, float music, float sfx), {
    var audio = Module.mhAudio;
    if (!audio)
    {
        return;
    }
    audio.master.gain.value = master;
    audio.music.gain.value = music;
    audio.sfx.gain.value = sfx;
});

EM_JS(void, mhAudioListenerJs, (float x, float y, float z, float fx, float fy, float fz, float ux, float uy, float uz), {
    var audio = Module.mhAudio;
    if (!audio || !audio.ctx.listener)
    {
        return;
    }
    var listener = audio.ctx.listener;
    if (listener.positionX)
    {
        listener.positionX.value = x;
        listener.positionY.value = y;
        listener.positionZ.value = z;
        listener.forwardX.value = fx;
        listener.forwardY.value = fy;
        listener.forwardZ.value = fz;
        listener.upX.value = ux;
        listener.upY.value = uy;
        listener.upZ.value = uz;
    }
});

EM_JS(void, mhAudioHrtfJs, (int enabled), {
    var audio = Module.mhAudio;
    if (!audio)
    {
        return;
    }
    audio.hrtf = !!enabled;
});

EM_JS(int, mhAudioUploadJs, (const float* interleaved, int frames, int channels, int rate), {
    var audio = Module.mhAudio;
    if (!audio || frames <= 0 || channels <= 0)
    {
        return 0;
    }
    var buffer = audio.ctx.createBuffer(channels, frames, rate);
    var count = frames * channels;
    var src = HEAPF32.subarray(interleaved >> 2, (interleaved >> 2) + count);
    for (var channel = 0; channel < channels; channel++)
    {
        var data = buffer.getChannelData(channel);
        for (var frame = 0; frame < frames; frame++)
        {
            data[frame] = src[frame * channels + channel];
        }
    }
    var id = audio.next++;
    audio.buffers[id] = buffer;
    return id;
});

EM_JS(int, mhAudioStartJs,
      (int bufferId, int loop, float volume, float pitch, int spatial, float x, float y, float z, int musicBus, float refDistance, float maxDistance),
      {
          var audio = Module.mhAudio;
          if (!audio || !audio.buffers[bufferId])
          {
              return 0;
          }
          if (Module.mhAudioUnlock && audio.ctx.state === "suspended")
          {
              audio.ctx.resume();
          }
          var src = audio.ctx.createBufferSource();
          src.buffer = audio.buffers[bufferId];
          src.loop = !!loop;
          src.playbackRate.value = pitch > 0 ? pitch : 1;
          var gain = audio.ctx.createGain();
          gain.gain.value = volume;
          var node = gain;
          var panner = null;
          if (spatial)
          {
              panner = audio.ctx.createPanner();
              panner.panningModel = audio.hrtf ? "HRTF" : "equalpower";
              panner.refDistance = refDistance > 0 ? refDistance : 1;
              panner.maxDistance = maxDistance > 0 ? maxDistance : 50;
              if (panner.positionX)
              {
                  panner.positionX.value = x;
                  panner.positionY.value = y;
                  panner.positionZ.value = z;
              }
              gain.connect(panner);
              node = panner;
          }
          node.connect(musicBus ? audio.music : audio.sfx);
          src.connect(gain);
          src.start();
          var id = audio.next++;
          audio.sources[id] = {src : src, gain : gain, panner : panner};
          src.onended = function() {
              if (audio.sources[id] && audio.sources[id].src === src)
              {
                  delete audio.sources[id];
              }
          };
          return id;
      });

EM_JS(void, mhAudioStopJs, (int sourceId), {
    var audio = Module.mhAudio;
    if (!audio || !audio.sources[sourceId])
    {
        return;
    }
    var rec = audio.sources[sourceId];
    try
    {
        rec.src.stop();
    }
    catch (err)
    {
    }
    delete audio.sources[sourceId];
});

EM_JS(void, mhAudioUpdateJs, (int sourceId, float volume, float pitch, int spatial, float x, float y, float z), {
    var audio = Module.mhAudio;
    if (!audio || !audio.sources[sourceId])
    {
        return;
    }
    var rec = audio.sources[sourceId];
    if (rec.gain)
    {
        rec.gain.gain.value = volume;
    }
    if (rec.src)
    {
        rec.src.playbackRate.value = pitch > 0 ? pitch : 1;
    }
    if (spatial && rec.panner && rec.panner.positionX)
    {
        rec.panner.positionX.value = x;
        rec.panner.positionY.value = y;
        rec.panner.positionZ.value = z;
    }
});

EM_JS(void, mhAudioShutdownJs, (), {
    var audio = Module.mhAudio;
    if (!audio)
    {
        return;
    }
    try
    {
        audio.ctx.close();
    }
    catch (err)
    {
    }
    Module.mhAudio = null;
});

// Sound streams its caller fills (createPcmStream). Each push is an AudioBuffer, scheduled
// right after the one before on the context's clock. A chunk keeps how much of it was heard
// (offset), so a pause can stop its sources and a resume schedule the rest again.
EM_JS(int, mhPcmCreateJs, (int channels, int rate, int musicBus), {
    var audio = Module.mhAudio;
    if (!audio)
    {
        return 0;
    }
    audio.pcm = audio.pcm || {};
    audio.pcmNext = audio.pcmNext || 1;
    var gain = audio.ctx.createGain();
    gain.connect(musicBus ? audio.music : audio.sfx);
    var id = audio.pcmNext++;
    audio.pcm[id] = {gain : gain, channels : channels, rate : rate, chunks : [], heard : 0, paused : false, cursor : 0};
    return id;
});

EM_JS(void, mhPcmScheduleJs, (int id), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (!s || s.paused)
    {
        return;
    }
    var now = audio.ctx.currentTime;
    for (var i = 0; i < s.chunks.length; i++)
    {
        var c = s.chunks[i];
        if (c.src)
        {
            continue;
        }
        var at = Math.max(s.cursor, now + 0.02);
        var src = audio.ctx.createBufferSource();
        src.buffer = c.buf;
        src.connect(s.gain);
        src.start(at, c.offset);
        c.src = src;
        c.start = at;
        s.cursor = at + c.dur - c.offset;
    }
});

EM_JS(int, mhPcmPushJs, (int id, const float* interleaved, int frames), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (!s || frames <= 0)
    {
        return 0;
    }
    var buf = audio.ctx.createBuffer(s.channels, frames, s.rate);
    var src = HEAPF32.subarray(interleaved >> 2, (interleaved >> 2) + frames * s.channels);
    for (var ch = 0; ch < s.channels; ch++)
    {
        var data = buf.getChannelData(ch);
        for (var f = 0; f < frames; f++)
        {
            data[f] = src[f * s.channels + ch];
        }
    }
    s.chunks.push({buf : buf, dur : frames / s.rate, offset : 0, src : null, start : 0});
    return 1;
});

// Drops chunks heard to the end, counting them.
EM_JS(void, mhPcmSweepJs, (int id), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (!s)
    {
        return;
    }
    var now = audio.ctx.currentTime;
    while (s.chunks.length > 0)
    {
        var c = s.chunks[0];
        if (!c.src || c.start + c.dur - c.offset > now)
        {
            break;
        }
        s.heard += c.dur - c.offset;
        s.chunks.shift();
    }
});

// 0: heard seconds, 1: queued seconds.
EM_JS(double, mhPcmTimeJs, (int id, int which), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (!s)
    {
        return 0;
    }
    var now = audio.ctx.currentTime;
    var partial = 0;
    if (s.chunks.length > 0 && s.chunks[0].src)
    {
        var c = s.chunks[0];
        partial = Math.min(Math.max(now - c.start, 0), c.dur - c.offset);
    }
    if (which == 0)
    {
        return s.heard + partial;
    }
    var queued = 0;
    for (var i = 0; i < s.chunks.length; i++)
    {
        queued += s.chunks[i].dur - s.chunks[i].offset;
    }
    return Math.max(queued - partial, 0);
});

EM_JS(int, mhPcmLiveJs, (int id), {
    var audio = Module.mhAudio;
    return audio && audio.pcm && audio.pcm[id] && audio.ctx.state === 'running' ? 1 : 0;
});

EM_JS(void, mhPcmPauseJs, (int id, int paused), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (!s || s.paused == !!paused)
    {
        return;
    }
    if (paused)
    {
        var now = audio.ctx.currentTime;
        for (var i = 0; i < s.chunks.length; i++)
        {
            var c = s.chunks[i];
            if (!c.src)
            {
                continue;
            }
            var played = Math.min(Math.max(now - c.start, 0), c.dur - c.offset);
            s.heard += played;
            c.offset += played;
            try
            {
                c.src.stop();
            }
            catch (err)
            {
            }
            c.src = null;
        }
        s.paused = true;
        s.cursor = 0;
    }
    else
    {
        s.paused = false;
    }
});

EM_JS(void, mhPcmVolumeJs, (int id, float volume), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (s)
    {
        s.gain.gain.value = volume;
    }
});

EM_JS(void, mhPcmClearJs, (int id, int destroy), {
    var audio = Module.mhAudio;
    var s = audio && audio.pcm ? audio.pcm[id] : null;
    if (!s)
    {
        return;
    }
    for (var i = 0; i < s.chunks.length; i++)
    {
        if (s.chunks[i].src)
        {
            try
            {
                s.chunks[i].src.stop();
            }
            catch (err)
            {
            }
        }
    }
    s.chunks = [];
    s.heard = 0;
    s.cursor = 0;
    if (destroy)
    {
        s.gain.disconnect();
        delete audio.pcm[id];
    }
});

float clampGain(float gain)
{
    if (gain < 0.f)
    {
        return 0.f;
    }
    if (gain > 4.f)
    {
        return 4.f;
    }
    return gain;
}

void applyGains()
{
    if (!g_ready)
    {
        return;
    }
    const float master = g_muted ? 0.f : g_master;
    mhAudioGainsJs(master, g_music, g_sfx);
}

std::string lowerExt(const std::filesystem::path& path)
{
    std::string ext = path.extension().string();
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

bool decodeWav(const std::filesystem::path& path, Clip& clip)
{
    unsigned int channels = 0;
    unsigned int rate = 0;
    drwav_uint64 frames = 0;
    float* samples = drwav_open_file_and_read_pcm_frames_f32(
        path.string().c_str(), &channels, &rate, &frames, nullptr);
    if (!samples)
    {
        return false;
    }
    if (channels == 0 || channels > 2 || rate == 0 || frames == 0 || frames > (drwav_uint64)(1u << 28))
    {
        drwav_free(samples, nullptr);
        return false;
    }
    clip.channels = static_cast<int>(channels);
    clip.rate = static_cast<int>(rate);
    clip.frames = static_cast<int>(frames);
    clip.samples.assign(samples, samples + static_cast<std::size_t>(frames * channels));
    drwav_free(samples, nullptr);
    return true;
}

bool decodeOgg(const std::filesystem::path& path, Clip& clip)
{
    int error = 0;
    stb_vorbis* vorbis = stb_vorbis_open_filename(path.string().c_str(), &error, nullptr);
    if (!vorbis)
    {
        return false;
    }
    const stb_vorbis_info info = stb_vorbis_get_info(vorbis);
    const int frames = stb_vorbis_stream_length_in_samples(vorbis);
    if (info.channels <= 0 || info.channels > 2 || info.sample_rate <= 0 || frames <= 0)
    {
        stb_vorbis_close(vorbis);
        return false;
    }
    clip.channels = info.channels;
    clip.rate = info.sample_rate;
    clip.frames = frames;
    clip.samples.resize(static_cast<std::size_t>(frames * info.channels));
    const int got = stb_vorbis_get_samples_float_interleaved(
        vorbis, info.channels, clip.samples.data(), frames * info.channels);
    stb_vorbis_close(vorbis);
    if (got <= 0)
    {
        return false;
    }
    clip.frames = got;
    clip.samples.resize(static_cast<std::size_t>(got * info.channels));
    return true;
}

const Clip* clipFor(const std::string& path)
{
    const auto found = g_clips.find(path);
    if (found != g_clips.end())
    {
        return &found->second;
    }
    const std::filesystem::path resolved = resolveResourcePath(std::filesystem::path(path));
    Clip clip;
    const std::string ext = lowerExt(resolved);
    const bool ok = ext == ".ogg" ? decodeOgg(resolved, clip) : decodeWav(resolved, clip);
    if (!ok)
    {
        logError("Audio clip was not loaded: %s", path.c_str());
        return nullptr;
    }
    clip.levels = detail::levelEnvelope(
        clip.samples.data(), static_cast<std::size_t>(clip.frames), clip.channels, clip.rate, 1.f);
    clip.bufferId = mhAudioUploadJs(clip.samples.data(), clip.frames, clip.channels, clip.rate);
    clip.samples.clear();
    clip.samples.shrink_to_fit();
    if (clip.bufferId == 0)
    {
        logError("Audio clip was not uploaded: %s", path.c_str());
        return nullptr;
    }
    const auto inserted = g_clips.emplace(path, std::move(clip));
    return &inserted.first->second;
}

float sourceVolume(const LiveSource& source)
{
    if (source.desc.mute)
    {
        return 0.f;
    }
    float volume = clampGain(source.desc.volume);
    if (source.desc.spatial)
    {
        volume *= g_directGain;
    }
    return volume;
}

int busIsMusic(Bus bus)
{
    return bus == Bus::Music ? 1 : 0;
}

void pushGains(const LiveSource& source)
{
    if (source.sourceId == 0)
    {
        return;
    }
    mhAudioUpdateJs(
        source.sourceId,
        sourceVolume(source),
        source.desc.pitch,
        source.desc.spatial ? 1 : 0,
        source.position.x,
        source.position.y,
        source.position.z);
}

} // namespace

bool init()
{
    if (g_ready)
    {
        return true;
    }
    if (!mhAudioEnsureJs())
    {
        logInfo("Web Audio is not available");
        return false;
    }
    g_ready = true;
    applyGains();
    logInfo("Audio: Web Audio");
    return true;
}

void shutdown()
{
    if (!g_ready)
    {
        return;
    }
    mhAudioShutdownJs();
    g_clips.clear();
    g_sources.clear();
    g_musicSource = 0;
    g_ready = false;
}

bool ready()
{
    return g_ready;
}

bool onAudioThread()
{
    return true;
}

void update()
{
    mh::flushPendingSoundSources();
    if (!g_ready)
    {
        return;
    }
    mhAudioResumeJs();
}

int persistentSourceCount()
{
    return static_cast<int>(g_sources.size());
}

int generatedSourceCount()
{
    return persistentSourceCount() + (g_musicSource != 0 ? 1 : 0);
}

void setMasterGain(float gain)
{
    g_master = clampGain(gain);
    applyGains();
}

void setMuted(bool muted)
{
    g_muted = muted;
    applyGains();
}

void setBusGain(Bus bus, float gain)
{
    if (bus == Bus::Master)
    {
        setMasterGain(gain);
        return;
    }
    if (bus == Bus::Music)
    {
        g_music = clampGain(gain);
    }
    else
    {
        g_sfx = clampGain(gain);
    }
    applyGains();
}

float busGain(Bus bus)
{
    if (bus == Bus::Master)
    {
        return g_master;
    }
    if (bus == Bus::Music)
    {
        return g_music;
    }
    return g_sfx;
}

bool playOneShot(const std::string& path)
{
    if (!g_ready)
    {
        return false;
    }
    const Clip* clip = clipFor(path);
    if (!clip)
    {
        return false;
    }
    return mhAudioStartJs(clip->bufferId, 0, 1.f, 1.f, 0, 0.f, 0.f, 0.f, 0, 1.f, 50.f) != 0;
}

bool playOneShot3D(const std::string& path, const vector3& worldPos)
{
    if (!g_ready)
    {
        return false;
    }
    const Clip* clip = clipFor(path);
    if (!clip)
    {
        return false;
    }
    return mhAudioStartJs(
               clip->bufferId, 0, g_directGain, 1.f, 1, worldPos.x, worldPos.y, worldPos.z, 0, 1.f, 50.f)
        != 0;
}

void setListener(const ListenerPose& pose)
{
    if (!g_ready)
    {
        return;
    }
    mhAudioListenerJs(
        pose.position.x,
        pose.position.y,
        pose.position.z,
        pose.forward.x,
        pose.forward.y,
        pose.forward.z,
        pose.up.x,
        pose.up.y,
        pose.up.z);
}

bool setHrtfEnabled(bool enabled)
{
    if (!g_ready)
    {
        return false;
    }
    g_hrtf = enabled;
    mhAudioHrtfJs(enabled ? 1 : 0);
    return true;
}

bool hrtfEnabled()
{
    return g_hrtf;
}

bool setReverbEnabled(bool enabled)
{
    (void)enabled;
    logInfo("Web Audio reverb is not available");
    return false;
}

bool reverbEnabled()
{
    return false;
}

void setReverbWet(float wet)
{
    (void)wet;
}

void setOcclusionParams(float directGain, float directLF, float sendGain)
{
    g_directGain = clampGain(directGain);
    g_directLf = clampGain(directLF);
    g_sendGain = clampGain(sendGain);
    (void)g_directLf;
    (void)g_sendGain;
}

bool playMusic(const std::string& path, bool loop)
{
    if (!g_ready)
    {
        return false;
    }
    stopMusic();
    const Clip* clip = clipFor(path);
    if (!clip)
    {
        return false;
    }
    g_musicSource = mhAudioStartJs(clip->bufferId, loop ? 1 : 0, 1.f, 1.f, 0, 0.f, 0.f, 0.f, 1, 1.f, 50.f);
    return g_musicSource != 0;
}

void stopMusic()
{
    if (g_musicSource != 0)
    {
        mhAudioStopJs(g_musicSource);
        g_musicSource = 0;
    }
}

bool musicPlaying()
{
    return g_musicSource != 0;
}

SourceId createSource(const SourceDesc& desc)
{
    if (!g_ready)
    {
        return 0;
    }
    if (!clipFor(desc.clip))
    {
        return 0;
    }
    const SourceId id = g_nextId++;
    LiveSource source;
    source.desc = desc;
    g_sources.emplace(id, std::move(source));
    return id;
}

void destroySource(SourceId id)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    if (found->second.sourceId != 0)
    {
        mhAudioStopJs(found->second.sourceId);
    }
    g_sources.erase(found);
}

bool playSource(SourceId id)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end() || !g_ready)
    {
        return false;
    }
    LiveSource& source = found->second;
    if (source.sourceId != 0)
    {
        mhAudioStopJs(source.sourceId);
        source.sourceId = 0;
    }
    const Clip* clip = clipFor(source.desc.clip);
    if (!clip)
    {
        return false;
    }
    source.sourceId = mhAudioStartJs(
        clip->bufferId,
        source.desc.loop ? 1 : 0,
        sourceVolume(source),
        source.desc.pitch,
        source.desc.spatial ? 1 : 0,
        source.position.x,
        source.position.y,
        source.position.z,
        busIsMusic(source.desc.bus),
        source.desc.refDistance,
        source.desc.maxDistance);
    source.playing = source.sourceId != 0;
    source.startedMs = emscripten_get_now();
    return source.playing;
}

void stopSource(SourceId id)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    if (found->second.sourceId != 0)
    {
        mhAudioStopJs(found->second.sourceId);
        found->second.sourceId = 0;
    }
    found->second.playing = false;
}

void pauseSource(SourceId id)
{
    stopSource(id);
}

void setSourceLoop(SourceId id, bool loop)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.loop = loop;
}

void setSourceVolume(SourceId id, float volume)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.volume = volume;
    pushGains(found->second);
}

void setSourcePitch(SourceId id, float pitch)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.pitch = pitch;
    pushGains(found->second);
}

void setSourceMute(SourceId id, bool mute)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.mute = mute;
    pushGains(found->second);
}

void setSourceSpatial(SourceId id, bool spatial)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.spatial = spatial;
}

void setSourceBus(SourceId id, Bus bus)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.bus = bus;
}

void setSourceDistances(SourceId id, float refDistance, float maxDistance)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.desc.refDistance = refDistance;
    found->second.desc.maxDistance = maxDistance;
}

void setSourcePosition(SourceId id, const vector3& worldPos)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end())
    {
        return;
    }
    found->second.position = worldPos;
    pushGains(found->second);
}

bool sourcePlaying(SourceId id)
{
    const auto found = g_sources.find(id);
    return found != g_sources.end() && found->second.playing;
}

float sourceLevel(SourceId id)
{
    const auto found = g_sources.find(id);
    if (found == g_sources.end() || !found->second.playing)
    {
        return 0.f;
    }
    const LiveSource& source = found->second;
    const auto clip = g_clips.find(source.desc.clip);
    if (clip == g_clips.end() || clip->second.rate <= 0)
    {
        return 0.f;
    }
    const float length = static_cast<float>(clip->second.frames) / static_cast<float>(clip->second.rate);
    float seconds = static_cast<float>((emscripten_get_now() - source.startedMs) / 1000.0) * std::max(source.desc.pitch, 0.001f);
    if (source.desc.loop && length > 0.f)
    {
        seconds = std::fmod(seconds, length);
    }
    return detail::levelAt(clip->second.levels, seconds);
}

float clipLevel(const std::string& path, float seconds)
{
    const Clip* clip = clipFor(path);
    return clip ? detail::levelAt(clip->levels, seconds) : 0.f;
}

PcmStreamId createPcmStream(int channels, int sampleRate, Bus bus)
{
    if (!g_ready || channels < 1 || channels > 2 || sampleRate < 8000 || sampleRate > 192000)
    {
        return 0;
    }
    return static_cast<PcmStreamId>(mhPcmCreateJs(channels, sampleRate, busIsMusic(bus)));
}

void destroyPcmStream(PcmStreamId id)
{
    if (id != 0)
    {
        mhPcmClearJs(static_cast<int>(id), 1);
    }
}

bool pushPcm(PcmStreamId id, const float* samples, int frames)
{
    if (id == 0 || !samples || frames <= 0 || !mhPcmPushJs(static_cast<int>(id), samples, frames))
    {
        return false;
    }
    mhPcmSweepJs(static_cast<int>(id));
    mhPcmScheduleJs(static_cast<int>(id));
    return true;
}

double pcmQueuedSeconds(PcmStreamId id)
{
    if (id == 0)
    {
        return 0.0;
    }
    mhPcmSweepJs(static_cast<int>(id));
    return mhPcmTimeJs(static_cast<int>(id), 1);
}

double pcmPlayedSeconds(PcmStreamId id)
{
    if (id == 0)
    {
        return 0.0;
    }
    mhPcmSweepJs(static_cast<int>(id));
    return mhPcmTimeJs(static_cast<int>(id), 0);
}

bool pcmLive(PcmStreamId id)
{
    return id != 0 && mhPcmLiveJs(static_cast<int>(id)) != 0;
}

void setPcmPaused(PcmStreamId id, bool paused)
{
    if (id == 0)
    {
        return;
    }
    mhPcmPauseJs(static_cast<int>(id), paused ? 1 : 0);
    if (!paused)
    {
        mhPcmScheduleJs(static_cast<int>(id));
    }
}

void setPcmVolume(PcmStreamId id, float volume)
{
    if (id != 0)
    {
        mhPcmVolumeJs(static_cast<int>(id), std::clamp(volume, 0.f, 1.f));
    }
}

void clearPcm(PcmStreamId id)
{
    if (id != 0)
    {
        mhPcmClearJs(static_cast<int>(id), 0);
    }
}

} // namespace mh::audio
