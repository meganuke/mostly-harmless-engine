#include "MostlyHarmless/Video.h"

#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>

#if defined(_MSC_VER)
#pragma warning(push, 0)
#endif
#define PL_MPEG_IMPLEMENTATION
#include "pl_mpeg.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

namespace mh
{
namespace
{
// Sound decoded ahead of what is heard. More hides a slow frame; less starts sooner.
constexpr double kAudioLead = 0.25;
// Pictures decoded in one update at most: past this a slow machine drops time, not frames
// forever.
constexpr int kMaxFramesPerUpdate = 8;

// pl_mpeg reading a part of a file: a loose file, or an entry of the game's pack where it
// lies. What its own file callbacks do, within the section.
void loadSection(plm_buffer_t* self, void* user)
{
    files::SectionReader& reader = *static_cast<files::SectionReader*>(user);
    if (self->discard_read_bytes)
    {
        plm_buffer_discard_read_bytes(self);
    }
    const size_t got = reader.read(self->bytes + self->length, self->capacity - self->length);
    self->length += got;
    if (got == 0)
    {
        self->has_ended = TRUE;
    }
}

void seekSection(plm_buffer_t*, size_t offset, void* user)
{
    static_cast<files::SectionReader*>(user)->seek(offset);
}

size_t tellSection(plm_buffer_t*, void* user)
{
    return static_cast<size_t>(static_cast<files::SectionReader*>(user)->tell());
}
} // namespace

bool isVideoFile(const std::string& path)
{
    std::string ext = std::filesystem::path(pathFromUtf8(path)).extension().string();
    std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return ext == ".mpg" || ext == ".mpeg";
}

struct VideoStream::Impl
{
    std::string path;
    // Where the decoder reads the file from as it plays: on disk, or in the game's pack.
    files::SectionReader reader;
    // The whole file, when it is an entry a pack holds deflated (video never is, by the
    // packer): the decoder reads from here.
    std::vector<std::uint8_t> packedBytes;
    plm_t* plm = nullptr;
    int width = 0;
    int height = 0;
    double frameRate = 0.0;
    double duration = 0.0;
    bool hasAudio = false;
    int sampleRate = 0;

    bool playing = false;
    bool finished = false;
    bool loop = false;
    bool muted = false;
    float volume = 1.f;
    audio::Bus bus = audio::Bus::Music;

    // Seconds from the start of the clip: what shows now.
    double clock = 0.0;
    // When the next picture is due, and whether the file has none left.
    double nextFrameTime = 0.0;
    bool videoEnded = false;
    bool audioEnded = false;

    audio::PcmStreamId pcm = 0;
    // The clip time of the first sample pushed since the stream was last cleared; below 0
    // when none has been.
    double audioBase = -1.0;
    // Where sound decoding is when it is thrown away (no device): the next frame's time.
    double audioDecoded = 0.0;

    std::vector<std::uint8_t> pixels;
    std::uint64_t serial = 0;

    RenderSystem* renderSystem = nullptr;
    std::unique_ptr<Texture> texture;
    std::uint64_t uploadedSerial = 0;

    bool wantsAudio() const { return hasAudio && !muted; }

    void destroyPcm()
    {
        if (pcm != 0)
        {
            audio::destroyPcmStream(pcm);
            pcm = 0;
        }
        audioBase = -1.0;
    }

    void ensurePcm()
    {
        if (pcm == 0 && wantsAudio() && audio::ready() && sampleRate > 0)
        {
            pcm = audio::createPcmStream(2, sampleRate, bus);
            audio::setPcmVolume(pcm, volume);
            audio::setPcmPaused(pcm, !playing);
            audioBase = -1.0;
        }
    }

    void resetAudio()
    {
        if (pcm != 0)
        {
            audio::clearPcm(pcm);
        }
        audioBase = -1.0;
        audioEnded = false;
    }

    void convert(plm_frame_t* frame)
    {
        if (!frame || pixels.empty())
        {
            return;
        }
        plm_frame_to_rgba(frame, pixels.data(), width * 4);
        ++serial;
    }

    // From the start, with nothing heard: open, rewind for a loop.
    void rewind()
    {
        plm_rewind(plm);
        clock = 0.0;
        nextFrameTime = 0.0;
        videoEnded = false;
        audioDecoded = 0.0;
        resetAudio();
        showFirstFrame();
    }

    void showFirstFrame()
    {
        plm_frame_t* frame = plm_decode_video(plm);
        if (frame)
        {
            convert(frame);
            nextFrameTime = frame->time + 1.0 / frameRate;
        }
        else
        {
            videoEnded = true;
        }
    }

    // Keeps the sound queue a little ahead of what is heard; with no device, throws away what
    // is decoded up to the clock so the demuxer does not keep it.
    void feedAudio()
    {
        if (!wantsAudio() || audioEnded)
        {
            return;
        }
        ensurePcm();
        const bool live = pcm != 0 && audio::pcmLive(pcm);
        if (!live)
        {
            if (pcm != 0 && audioBase >= 0.0)
            {
                resetAudio();
            }
            while (audioDecoded <= clock)
            {
                plm_samples_t* samples = plm_decode_audio(plm);
                if (!samples)
                {
                    audioEnded = true;
                    return;
                }
                audioDecoded = samples->time + static_cast<double>(samples->count) / sampleRate;
            }
            return;
        }
        while (audio::pcmQueuedSeconds(pcm) < kAudioLead)
        {
            plm_samples_t* samples = plm_decode_audio(plm);
            if (!samples)
            {
                audioEnded = true;
                return;
            }
            audioDecoded = samples->time + static_cast<double>(samples->count) / sampleRate;
            // Sound from before the picture (a seek lands on a picture) is not played.
            if (audioDecoded <= clock)
            {
                continue;
            }
            if (audioBase < 0.0)
            {
                audioBase = samples->time;
            }
            audio::pushPcm(pcm, samples->interleaved, static_cast<int>(samples->count));
        }
    }

    void advanceClock(float dt)
    {
        if (pcm != 0 && audioBase >= 0.0 && audio::pcmLive(pcm) && !audioEnded)
        {
            // What has been heard is the time; it stands still while the sound runs dry.
            clock = std::max(clock, audioBase + audio::pcmPlayedSeconds(pcm));
        }
        else if (pcm != 0 && audioBase >= 0.0 && audio::pcmLive(pcm) && audio::pcmQueuedSeconds(pcm) > 0.0)
        {
            // The track has ended but its last samples are still being heard.
            clock = std::max(clock, audioBase + audio::pcmPlayedSeconds(pcm));
        }
        else
        {
            clock += std::max(0.f, dt);
        }
    }

    void decodeDueFrames()
    {
        for (int i = 0; i < kMaxFramesPerUpdate && !videoEnded && clock >= nextFrameTime; ++i)
        {
            plm_frame_t* frame = plm_decode_video(plm);
            if (!frame)
            {
                videoEnded = true;
                // The end is now known for sure.
                duration = std::max(duration, nextFrameTime);
                break;
            }
            nextFrameTime = frame->time + 1.0 / frameRate;
            // Only the last due picture is shown, but each is decoded: the next depends on it.
            if (nextFrameTime > clock || i + 1 == kMaxFramesPerUpdate)
            {
                convert(frame);
            }
        }
        if (!videoEnded && clock >= nextFrameTime)
        {
            // Too far behind: the time waits for the pictures.
            clock = nextFrameTime;
        }
    }

    bool atEnd() const
    {
        if (!videoEnded)
        {
            return false;
        }
        if (!wantsAudio() || pcm == 0 || !audio::pcmLive(pcm))
        {
            return clock >= nextFrameTime - 1e-6;
        }
        return audioEnded && audio::pcmQueuedSeconds(pcm) <= 0.0;
    }
};

VideoStream::VideoStream()
    : m(std::make_unique<Impl>())
{
}

VideoStream::~VideoStream()
{
    close();
}

bool VideoStream::open(const std::string& path)
{
    const int oldWidth = m->width;
    const int oldHeight = m->height;
    // The texture survives a file of the same size.
    std::unique_ptr<Texture> keptTexture;
    RenderSystem* keptRenderer = m->renderSystem;
    if (m->texture)
    {
        keptTexture = std::move(m->texture);
    }
    m->renderSystem = nullptr;
    close();

    const std::filesystem::path resolved = resolveResourcePath(pathFromUtf8(path));
    // Streamed from disk, a loose file and an entry of the game's pack alike.
    bool found = false;
    plm_t* plm = nullptr;
    m->packedBytes.clear();
    files::Section section;
    if (files::section(resolved, section) && m->reader.open(section))
    {
        found = true;
        plm_buffer_t* buffer = plm_buffer_create_with_callbacks(
            loadSection, seekSection, tellSection, static_cast<size_t>(section.size), &m->reader);
        plm = plm_create_with_buffer(buffer, 1);
    }
    else if (files::read(resolved, m->packedBytes) && !m->packedBytes.empty())
    {
        found = true;
        plm = plm_create_with_memory(m->packedBytes.data(), m->packedBytes.size(), 0);
    }
    if (!plm || !plm_has_headers(plm) || plm_get_num_video_streams(plm) < 1 || plm_get_width(plm) <= 0 ||
        plm_get_height(plm) <= 0)
    {
        if (plm)
        {
            plm_destroy(plm);
        }
        m->reader.close();
        m->packedBytes.clear();
        logError(
            found ? "Video: %s is not MPEG-1 video in an MPEG program stream (.mpg)" : "Video: cannot open %s",
            pathToUtf8(resolved).c_str());
        if (keptTexture && keptRenderer)
        {
            keptRenderer->forgetTexture(keptTexture.get());
        }
        return false;
    }
    plm_set_loop(plm, 0);
    m->plm = plm;
    m->path = path;
    m->width = plm_get_width(plm);
    m->height = plm_get_height(plm);
    m->frameRate = plm_get_framerate(plm) > 0.0 ? plm_get_framerate(plm) : 30.0;
    m->hasAudio = plm_get_num_audio_streams(plm) > 0;
    m->sampleRate = m->hasAudio ? plm_get_samplerate(plm) : 0;
    plm_set_audio_enabled(plm, m->wantsAudio() ? 1 : 0);
    // pl_mpeg gives the time of the last packet that starts a picture, a little short; it
    // grows to the real end once playing reaches it.
    m->duration = std::max(0.0, plm_get_duration(plm)) + 1.0 / m->frameRate;
    m->pixels.assign(static_cast<std::size_t>(m->width) * static_cast<std::size_t>(m->height) * 4u, 0);
    for (std::size_t i = 3; i < m->pixels.size(); i += 4)
    {
        m->pixels[i] = 255;
    }
    m->playing = false;
    m->finished = false;
    m->rewind();

    if (keptTexture)
    {
        if (oldWidth == m->width && oldHeight == m->height)
        {
            m->texture = std::move(keptTexture);
            m->renderSystem = keptRenderer;
            m->uploadedSerial = 0;
        }
        else if (keptRenderer)
        {
            keptRenderer->forgetTexture(keptTexture.get());
        }
    }
    return true;
}

void VideoStream::close()
{
    releaseTexture();
    m->destroyPcm();
    if (m->plm)
    {
        plm_destroy(m->plm);
        m->plm = nullptr;
    }
    m->reader.close();
    m->packedBytes.clear();
    m->path.clear();
    m->width = 0;
    m->height = 0;
    m->frameRate = 0.0;
    m->duration = 0.0;
    m->hasAudio = false;
    m->sampleRate = 0;
    m->playing = false;
    m->finished = false;
    m->clock = 0.0;
    m->pixels.clear();
}

bool VideoStream::isOpen() const
{
    return m->plm != nullptr;
}

const std::string& VideoStream::path() const
{
    return m->path;
}

int VideoStream::width() const
{
    return m->width;
}

int VideoStream::height() const
{
    return m->height;
}

double VideoStream::frameRate() const
{
    return m->frameRate;
}

double VideoStream::duration() const
{
    return m->duration;
}

bool VideoStream::hasAudio() const
{
    return m->hasAudio;
}

void VideoStream::play()
{
    if (!m->plm || m->playing)
    {
        return;
    }
    if (m->finished)
    {
        m->rewind();
        m->finished = false;
    }
    m->playing = true;
    if (m->pcm != 0)
    {
        audio::setPcmPaused(m->pcm, false);
    }
}

void VideoStream::pause()
{
    m->playing = false;
    if (m->pcm != 0)
    {
        audio::setPcmPaused(m->pcm, true);
    }
}

void VideoStream::stop()
{
    pause();
    if (m->plm)
    {
        m->rewind();
        m->finished = false;
    }
}

bool VideoStream::playing() const
{
    return m->playing;
}

bool VideoStream::finished() const
{
    return m->finished;
}

void VideoStream::setLoop(bool loop)
{
    m->loop = loop;
}

bool VideoStream::loop() const
{
    return m->loop;
}

void VideoStream::setVolume(float volume)
{
    m->volume = std::clamp(volume, 0.f, 1.f);
    if (m->pcm != 0)
    {
        audio::setPcmVolume(m->pcm, m->volume);
    }
}

float VideoStream::volume() const
{
    return m->volume;
}

void VideoStream::setMuted(bool muted)
{
    if (m->muted == muted)
    {
        return;
    }
    m->muted = muted;
    if (!m->plm)
    {
        return;
    }
    if (muted)
    {
        m->destroyPcm();
        plm_set_audio_enabled(m->plm, 0);
    }
    else if (m->hasAudio)
    {
        // The track starts again from the picture: decoding skips what is before it.
        plm_set_audio_enabled(m->plm, 1);
        const double at = m->clock;
        seek(at);
    }
}

bool VideoStream::muted() const
{
    return m->muted;
}

void VideoStream::setBus(audio::Bus bus)
{
    if (m->bus == bus)
    {
        return;
    }
    m->bus = bus;
    if (m->pcm != 0)
    {
        // A stream keeps the bus it was made on: make it again from where the picture is.
        m->destroyPcm();
        if (m->plm)
        {
            const double at = m->clock;
            seek(at);
        }
    }
}

audio::Bus VideoStream::bus() const
{
    return m->bus;
}

void VideoStream::seek(double seconds)
{
    if (!m->plm)
    {
        return;
    }
    const double target = std::clamp(seconds, 0.0, std::max(0.0, m->duration - 1.0 / m->frameRate));
    if (target <= 0.0)
    {
        m->rewind();
        m->finished = false;
        return;
    }
    plm_frame_t* frame = plm_seek_frame(m->plm, target, 1);
    m->resetAudio();
    if (!frame)
    {
        m->rewind();
        m->finished = false;
        return;
    }
    m->convert(frame);
    m->clock = frame->time;
    m->nextFrameTime = frame->time + 1.0 / m->frameRate;
    m->audioDecoded = 0.0;
    m->videoEnded = false;
    m->finished = false;
}

double VideoStream::time() const
{
    return m->clock;
}

void VideoStream::update(float dt)
{
    if (!m->plm || !m->playing)
    {
        return;
    }
    m->feedAudio();
    m->advanceClock(dt);
    m->decodeDueFrames();
    m->feedAudio();
    if (m->atEnd())
    {
        if (m->loop)
        {
            m->rewind();
            if (m->pcm != 0)
            {
                audio::setPcmPaused(m->pcm, false);
            }
        }
        else
        {
            m->finished = true;
            m->playing = false;
            if (m->pcm != 0)
            {
                audio::setPcmPaused(m->pcm, true);
            }
        }
    }
}

const std::vector<std::uint8_t>& VideoStream::pixels() const
{
    return m->pixels;
}

std::uint64_t VideoStream::frameSerial() const
{
    return m->serial;
}

Texture* VideoStream::texture(RenderSystem& renderSystem)
{
    if (!m->plm || m->pixels.empty())
    {
        return m->texture.get();
    }
    if (m->texture && m->renderSystem != &renderSystem)
    {
        releaseTexture();
    }
    if (!m->texture)
    {
        m->texture = renderSystem.createDynamicTexture(m->width, m->height);
        m->renderSystem = m->texture ? &renderSystem : nullptr;
        m->uploadedSerial = 0;
        if (!m->texture)
        {
            return nullptr;
        }
    }
    if (m->uploadedSerial != m->serial)
    {
        renderSystem.updateTexture(m->texture.get(), m->pixels.data());
        m->uploadedSerial = m->serial;
    }
    return m->texture.get();
}

Texture* VideoStream::currentTexture() const
{
    return m->texture.get();
}

void VideoStream::releaseTexture()
{
    if (m->texture && m->renderSystem)
    {
        m->renderSystem->forgetTexture(m->texture.get());
    }
    m->texture.reset();
    m->renderSystem = nullptr;
    m->uploadedSerial = 0;
}

} // namespace mh
