#include "Audio/AudioStream.h"

#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"
#include "Platform.h"

#include <AL/al.h>

#include "dr_wav.h"

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#undef STB_VORBIS_HEADER_ONLY

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace mh::audio
{
namespace
{

constexpr int kAlBufferCount = 4;
constexpr std::size_t kAlBufferBytes = 32u * 1024u; // ~32 KB PCM per AL buffer
constexpr std::size_t kDecodeFrames = 4096u;        // frames per worker read
constexpr std::size_t kPcmQueueMaxChunks = 8u;

enum class StreamFormat
{
    Wav,
    Ogg
};

struct MusicState
{
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::vector<std::int16_t>> pcmQueue;
    bool workerStop = false;
    bool eos = false;
    bool loop = true;
    bool active = false;

    StreamFormat streamFormat = StreamFormat::Wav;
    unsigned channels = 0;
    unsigned sampleRate = 0;
    ALenum alFormat = AL_FORMAT_MONO16;

    std::thread worker;

    ALuint source = 0;
    ALuint buffers[kAlBufferCount]{};
    int freeBufferCount = 0;
    ALuint freeBuffers[kAlBufferCount]{};

    float sourceGain = 1.f;
};

MusicState g_music;

std::filesystem::path resolveAudioPath(const std::string& path)
{
    return resolveResourcePath(std::filesystem::path(path));
}

bool extensionIs(const std::filesystem::path& p, const char* ext)
{
    std::string e = p.extension().string();
    std::transform(e.begin(), e.end(), e.begin(), [](unsigned char c) {
        return static_cast<char>(std::tolower(c));
    });
    return e == ext;
}

void clearPcmQueueLocked()
{
    g_music.pcmQueue.clear();
}

void destroyMusicAl()
{
    if (g_music.source != 0)
    {
        alSourceStop(g_music.source);
        alSourcei(g_music.source, AL_BUFFER, 0);
        alDeleteSources(1, &g_music.source);
        g_music.source = 0;
    }
    for (int i = 0; i < kAlBufferCount; ++i)
    {
        if (g_music.buffers[i] != 0)
        {
            alDeleteBuffers(1, &g_music.buffers[i]);
            g_music.buffers[i] = 0;
        }
    }
    g_music.freeBufferCount = 0;
}

void pushChunk(std::vector<std::int16_t>&& chunk)
{
    std::unique_lock<std::mutex> lock(g_music.mutex);
    g_music.cv.wait(lock, [] {
        return g_music.workerStop || g_music.pcmQueue.size() < kPcmQueueMaxChunks;
    });
    if (g_music.workerStop)
    {
        return;
    }
    g_music.pcmQueue.push_back(std::move(chunk));
    lock.unlock();
    g_music.cv.notify_all();
}

void markEos()
{
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        g_music.eos = true;
    }
    g_music.cv.notify_all();
}

bool workerShouldStop()
{
    std::lock_guard<std::mutex> lock(g_music.mutex);
    return g_music.workerStop;
}

// dr_wav reading a part of a file: a loose file, or an entry of the game's pack where it lies.
size_t readSection(void* user, void* out, size_t bytes)
{
    return static_cast<files::SectionReader*>(user)->read(out, bytes);
}

drwav_bool32 seekSection(void* user, int offset, drwav_seek_origin origin)
{
    files::SectionReader& reader = *static_cast<files::SectionReader*>(user);
    std::int64_t base = 0;
    if (origin == DRWAV_SEEK_CUR)
    {
        base = static_cast<std::int64_t>(reader.tell());
    }
    else if (origin == DRWAV_SEEK_END)
    {
        base = static_cast<std::int64_t>(reader.size());
    }
    const std::int64_t target = base + offset;
    return target >= 0 && reader.seek(static_cast<std::uint64_t>(target)) ? DRWAV_TRUE : DRWAV_FALSE;
}

drwav_bool32 tellSection(void* user, drwav_int64* cursor)
{
    *cursor = static_cast<drwav_int64>(static_cast<files::SectionReader*>(user)->tell());
    return DRWAV_TRUE;
}

void decodeWavWorker(const std::filesystem::path& path, bool loop)
{
    drwav wav{};
    // Read from disk as it plays, in the game's pack too. Only an entry a pack holds deflated
    // is read whole, and kept while it decodes.
    files::Section section;
    files::SectionReader reader;
    std::vector<std::uint8_t> packedBytes;
    bool opened = false;
    if (files::section(path, section) && reader.open(section))
    {
        opened = drwav_init(&wav, readSection, seekSection, tellSection, &reader, nullptr) != 0;
    }
    else if (files::read(path, packedBytes))
    {
        opened = drwav_init_memory(&wav, packedBytes.data(), packedBytes.size(), nullptr) != 0;
    }
    if (!opened)
    {
        logError("mh::audio: music WAV open failed: %s", path.string().c_str());
        markEos();
        return;
    }

    if (wav.channels == 0 || wav.channels > 2 || wav.sampleRate == 0)
    {
        logError("mh::audio: music WAV unsupported layout: %s", path.string().c_str());
        drwav_uninit(&wav);
        markEos();
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        g_music.channels = wav.channels;
        g_music.sampleRate = static_cast<unsigned>(wav.sampleRate);
        g_music.alFormat = (wav.channels == 1) ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
    }

    std::vector<std::int16_t> scratch(kDecodeFrames * wav.channels);

    while (!workerShouldStop())
    {
        const drwav_uint64 got =
            drwav_read_pcm_frames_s16(&wav, kDecodeFrames, scratch.data());
        if (got == 0)
        {
            if (loop)
            {
                if (!drwav_seek_to_pcm_frame(&wav, 0))
                {
                    logError("mh::audio: music WAV seek failed");
                    break;
                }
                continue;
            }
            break;
        }

        std::vector<std::int16_t> chunk(
            scratch.begin(),
            scratch.begin() + static_cast<std::ptrdiff_t>(got * wav.channels));
        pushChunk(std::move(chunk));
    }

    drwav_uninit(&wav);
    markEos();
}

void decodeOggWorker(const std::filesystem::path& path, bool loop)
{
    int error = 0;
    // Read from disk as it plays, in the game's pack too: stb_vorbis is given the pack's file
    // at the entry and the entry's length. It keeps places in 32 bits, so an entry that ends
    // past 2 GB into its pack is read whole, like one that is deflated.
    stb_vorbis* vorb = nullptr;
    std::vector<std::uint8_t> packedBytes;
    files::Section section;
    if (files::section(path, section) && section.offset + section.size <= 0x7fffffffull)
    {
#if defined(_WIN32)
        std::FILE* file = _wfopen(section.file.wstring().c_str(), L"rb");
#else
        std::FILE* file = std::fopen(section.file.string().c_str(), "rb");
#endif
        if (file && std::fseek(file, static_cast<long>(section.offset), SEEK_SET) == 0)
        {
            // Closed by stb_vorbis_close, and by this call when it fails.
            vorb = stb_vorbis_open_file_section(file, 1, &error, nullptr, static_cast<unsigned int>(section.size));
        }
        else if (file)
        {
            std::fclose(file);
        }
    }
    else if (files::read(path, packedBytes))
    {
        vorb = stb_vorbis_open_memory(packedBytes.data(), static_cast<int>(packedBytes.size()), &error, nullptr);
    }
    if (!vorb)
    {
        logError("mh::audio: music OGG open failed (%d): %s", error, path.string().c_str());
        markEos();
        return;
    }

    const stb_vorbis_info info = stb_vorbis_get_info(vorb);
    if (info.channels <= 0 || info.channels > 2 || info.sample_rate == 0)
    {
        logError("mh::audio: music OGG unsupported layout: %s", path.string().c_str());
        stb_vorbis_close(vorb);
        markEos();
        return;
    }

    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        g_music.channels = static_cast<unsigned>(info.channels);
        g_music.sampleRate = info.sample_rate;
        g_music.alFormat = (info.channels == 1) ? AL_FORMAT_MONO16 : AL_FORMAT_STEREO16;
    }

    std::vector<std::int16_t> scratch(kDecodeFrames * static_cast<unsigned>(info.channels));

    while (!workerShouldStop())
    {
        const int got = stb_vorbis_get_samples_short_interleaved(
            vorb, info.channels, scratch.data(), static_cast<int>(kDecodeFrames * info.channels));
        if (got == 0)
        {
            if (loop)
            {
                if (!stb_vorbis_seek_start(vorb))
                {
                    logError("mh::audio: music OGG seek failed");
                    break;
                }
                continue;
            }
            break;
        }

        std::vector<std::int16_t> chunk(
            scratch.begin(),
            scratch.begin() + static_cast<std::ptrdiff_t>(got * info.channels));
        pushChunk(std::move(chunk));
    }

    stb_vorbis_close(vorb);
    markEos();
}

void musicWorkerMain(std::filesystem::path path, StreamFormat format, bool loop)
{
    if (format == StreamFormat::Wav)
    {
        decodeWavWorker(path, loop);
    }
    else
    {
        decodeOggWorker(path, loop);
    }
}

bool ensureMusicAl()
{
    if (g_music.source != 0)
    {
        return true;
    }

    while (alGetError() != AL_NO_ERROR)
    {
    }
    alGenSources(1, &g_music.source);
    alGenBuffers(kAlBufferCount, g_music.buffers);
    if (g_music.source == 0)
    {
        logError("mh::audio: music alGenSources failed");
        destroyMusicAl();
        return false;
    }
    for (int i = 0; i < kAlBufferCount; ++i)
    {
        if (g_music.buffers[i] == 0)
        {
            logError("mh::audio: music alGenBuffers failed");
            destroyMusicAl();
            return false;
        }
    }

    alSourcei(g_music.source, AL_SOURCE_RELATIVE, AL_TRUE);
    alSource3f(g_music.source, AL_POSITION, 0.f, 0.f, 0.f);
    alSourcef(g_music.source, AL_GAIN, g_music.sourceGain);
    alSourcei(g_music.source, AL_LOOPING, AL_FALSE); // loop via decoder seek

    g_music.freeBufferCount = kAlBufferCount;
    for (int i = 0; i < kAlBufferCount; ++i)
    {
        g_music.freeBuffers[i] = g_music.buffers[i];
    }
    const ALenum err = alGetError();
    if (err != AL_NO_ERROR)
    {
        logError("mh::audio: music AL setup failed (0x%x)", static_cast<unsigned>(err));
        destroyMusicAl();
        return false;
    }
    return true;
}

void reclaimProcessedBuffers()
{
    if (g_music.source == 0)
    {
        return;
    }

    ALint processed = 0;
    alGetSourcei(g_music.source, AL_BUFFERS_PROCESSED, &processed);
    while (processed-- > 0)
    {
        ALuint buf = 0;
        alSourceUnqueueBuffers(g_music.source, 1, &buf);
        if (buf != 0 && g_music.freeBufferCount < kAlBufferCount)
        {
            g_music.freeBuffers[g_music.freeBufferCount++] = buf;
        }
    }
}

// Pull interleaved PCM from the decode queue into `out` (up to maxSamples).
std::size_t pullPcm(std::int16_t* out, std::size_t maxSamples)
{
    std::size_t filled = 0;
    std::unique_lock<std::mutex> lock(g_music.mutex);
    while (filled < maxSamples && !g_music.pcmQueue.empty())
    {
        auto& front = g_music.pcmQueue.front();
        const std::size_t take = std::min(front.size(), maxSamples - filled);
        std::memcpy(out + filled, front.data(), take * sizeof(std::int16_t));
        filled += take;
        if (take == front.size())
        {
            g_music.pcmQueue.pop_front();
        }
        else
        {
            front.erase(front.begin(), front.begin() + static_cast<std::ptrdiff_t>(take));
        }
    }
    if (filled > 0)
    {
        lock.unlock();
        g_music.cv.notify_all();
    }
    return filled;
}

bool queueAvailableBuffers()
{
    if (g_music.source == 0 || g_music.sampleRate == 0 || g_music.channels == 0)
    {
        // Wait until worker publishes format.
        std::lock_guard<std::mutex> lock(g_music.mutex);
        if (g_music.sampleRate == 0 || g_music.channels == 0)
        {
            return false;
        }
    }

    const std::size_t maxSamples = kAlBufferBytes / sizeof(std::int16_t);
    std::vector<std::int16_t> pcm(maxSamples);

    bool queuedAny = false;
    while (g_music.freeBufferCount > 0)
    {
        const std::size_t got = pullPcm(pcm.data(), maxSamples);
        if (got == 0)
        {
            break;
        }

        // Align to whole frames.
        const unsigned ch = g_music.channels;
        const std::size_t frameSamples = (got / ch) * ch;
        if (frameSamples == 0)
        {
            break;
        }

        const ALuint buf = g_music.freeBuffers[--g_music.freeBufferCount];
        const ALsizei bytes = static_cast<ALsizei>(frameSamples * sizeof(std::int16_t));

        alBufferData(buf, g_music.alFormat, pcm.data(), bytes, static_cast<ALsizei>(g_music.sampleRate));
        if (alGetError() != AL_NO_ERROR)
        {
            logError("mh::audio: music alBufferData failed");
            g_music.freeBuffers[g_music.freeBufferCount++] = buf;
            break;
        }

        alSourceQueueBuffers(g_music.source, 1, &buf);
        if (alGetError() != AL_NO_ERROR)
        {
            logError("mh::audio: music alSourceQueueBuffers failed");
            g_music.freeBuffers[g_music.freeBufferCount++] = buf;
            break;
        }
        queuedAny = true;
    }
    return queuedAny;
}

void restartIfUnderrun()
{
    if (g_music.source == 0)
    {
        return;
    }

    ALint queued = 0;
    alGetSourcei(g_music.source, AL_BUFFERS_QUEUED, &queued);
    if (queued <= 0)
    {
        return;
    }

    ALint state = AL_STOPPED;
    alGetSourcei(g_music.source, AL_SOURCE_STATE, &state);
    if (state != AL_PLAYING)
    {
        alSourcePlay(g_music.source);
    }
}

bool streamFinished()
{
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        if (!g_music.eos || !g_music.pcmQueue.empty())
        {
            return false;
        }
    }
    if (g_music.source == 0)
    {
        return true;
    }
    ALint queued = 0;
    alGetSourcei(g_music.source, AL_BUFFERS_QUEUED, &queued);
    ALint state = AL_STOPPED;
    alGetSourcei(g_music.source, AL_SOURCE_STATE, &state);
    return queued == 0 && state != AL_PLAYING;
}

void joinWorker()
{
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        g_music.workerStop = true;
    }
    g_music.cv.notify_all();
    if (g_music.worker.joinable())
    {
        g_music.worker.join();
    }
}

} // namespace

namespace detail
{

void musicApplySourceGain(float gain)
{
    g_music.sourceGain = gain;
    if (g_music.source != 0)
    {
        alSourcef(g_music.source, AL_GAIN, gain);
    }
}

bool musicIsPlaying()
{
    return g_music.active;
}

void musicUpdate()
{
    if (!g_music.active)
    {
        return;
    }

    // Publish format from worker if not yet copied for AL path.
    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        (void)lock;
    }

    if (!ensureMusicAl())
    {
        stopMusic();
        return;
    }

    reclaimProcessedBuffers();
    queueAvailableBuffers();
    restartIfUnderrun();

    if (streamFinished())
    {
        // Non-loop track drained — quiet stop without tearing AL until stopMusic/shutdown.
        g_music.active = false;
        joinWorker();
        if (g_music.source != 0)
        {
            alSourceStop(g_music.source);
            alSourcei(g_music.source, AL_BUFFER, 0);
        }
        g_music.freeBufferCount = kAlBufferCount;
        for (int i = 0; i < kAlBufferCount; ++i)
        {
            g_music.freeBuffers[i] = g_music.buffers[i];
        }
        {
            std::lock_guard<std::mutex> lock(g_music.mutex);
            clearPcmQueueLocked();
            g_music.eos = true;
        }
    }
}

void musicShutdown()
{
    stopMusic();
    destroyMusicAl();
}

} // namespace detail

bool playMusic(const std::string& path, bool loop)
{
    if (!ready())
    {
        logInfo("mh::audio: playMusic skipped (not ready): %s", path.c_str());
        return false;
    }

    stopMusic();

    const std::filesystem::path resolved = resolveAudioPath(path);
    std::error_code ec;
    if (!files::exists(resolved))
    {
        logError("mh::audio: missing music file: %s (resolved %s)", path.c_str(), resolved.string().c_str());
        return false;
    }

    StreamFormat format = StreamFormat::Wav;
    if (extensionIs(resolved, ".ogg"))
    {
        format = StreamFormat::Ogg;
    }
    else if (extensionIs(resolved, ".wav"))
    {
        format = StreamFormat::Wav;
    }
    else
    {
        logError("mh::audio: unsupported music format: %s", resolved.string().c_str());
        return false;
    }

    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        clearPcmQueueLocked();
        g_music.workerStop = false;
        g_music.eos = false;
        g_music.loop = loop;
        g_music.channels = 0;
        g_music.sampleRate = 0;
        g_music.streamFormat = format;
    }

    if (!ensureMusicAl())
    {
        return false;
    }

    alSourceStop(g_music.source);
    alSourcei(g_music.source, AL_BUFFER, 0);
    g_music.freeBufferCount = kAlBufferCount;
    for (int i = 0; i < kAlBufferCount; ++i)
    {
        g_music.freeBuffers[i] = g_music.buffers[i];
    }
    alSourcef(g_music.source, AL_GAIN, g_music.sourceGain);

    try
    {
        g_music.worker = std::thread(musicWorkerMain, resolved, format, loop);
    }
    catch (...)
    {
        logError("mh::audio: failed to start music decode thread");
        return false;
    }

    g_music.active = true;

    // Wait briefly for decoder to publish format (or fail), then prime AL buffers.
    bool formatReady = false;
    for (int i = 0; i < 100; ++i)
    {
        bool eos = false;
        {
            std::lock_guard<std::mutex> lock(g_music.mutex);
            formatReady = g_music.sampleRate != 0 && g_music.channels != 0;
            eos = g_music.eos && g_music.pcmQueue.empty() && !formatReady;
        }
        if (formatReady)
        {
            break;
        }
        if (eos)
        {
            logError("mh::audio: playMusic decode failed to start: %s", resolved.string().c_str());
            stopMusic();
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    if (!formatReady)
    {
        logError("mh::audio: playMusic timed out waiting for decoder: %s", resolved.string().c_str());
        stopMusic();
        return false;
    }

    for (int i = 0; i < 64 && g_music.freeBufferCount > 0; ++i)
    {
        reclaimProcessedBuffers();
        if (!queueAvailableBuffers())
        {
            if (g_music.freeBufferCount < kAlBufferCount)
            {
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        if (g_music.freeBufferCount == 0)
        {
            break;
        }
    }
    restartIfUnderrun();

    logInfo("mh::audio: playMusic %s (loop=%s)", resolved.string().c_str(), loop ? "true" : "false");
    return true;
}

void stopMusic()
{
    if (!g_music.active && !g_music.worker.joinable() && g_music.source == 0)
    {
        return;
    }

    g_music.active = false;
    joinWorker();

    if (g_music.source != 0)
    {
        alSourceStop(g_music.source);
        alSourcei(g_music.source, AL_BUFFER, 0);
        g_music.freeBufferCount = kAlBufferCount;
        for (int i = 0; i < kAlBufferCount; ++i)
        {
            g_music.freeBuffers[i] = g_music.buffers[i];
        }
    }

    {
        std::lock_guard<std::mutex> lock(g_music.mutex);
        clearPcmQueueLocked();
        g_music.eos = true;
        g_music.channels = 0;
        g_music.sampleRate = 0;
    }
}

bool musicPlaying()
{
    return detail::musicIsPlaying();
}

} // namespace mh::audio
