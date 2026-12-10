#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Audio.h"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace mh
{

class RenderSystem;
class Texture;

// The file extension a video has: MPEG-1 video with MP2 sound in an MPEG program stream
// (pl_mpeg). Other formats are converted with ffmpeg (docs/video.md).
inline constexpr const char* kVideoExtension = ".mpg";
// True for .mpg and .mpeg, in any case.
MH_API bool isVideoFile(const std::string& path);

// A video being played: it reads the file, keeps the time, and has the picture due now as
// RGBA and as a texture. Everything happens in update, on the main thread, with no thread of
// its own. With sound, the time is the sound's (what has been heard) and the picture follows
// it; without, or when the device does not play, the time is the sum of update's dt.
class MH_API VideoStream
{
public:
    VideoStream();
    ~VideoStream();
    VideoStream(const VideoStream&) = delete;
    VideoStream& operator=(const VideoStream&) = delete;

    // A .mpg under contentDir(), or an absolute path. It shows its first picture at once and
    // stays paused until play. False, and a log line, for a file that is missing or is not
    // MPEG-1 video.
    bool open(const std::string& path);
    void close();
    bool isOpen() const;
    // As open was given it.
    const std::string& path() const;

    int width() const;
    int height() const;
    double frameRate() const;
    // Seconds; 0 when not open.
    double duration() const;
    // Whether the file has a sound track (muted or not).
    bool hasAudio() const;

    void play();
    void pause();
    // Pauses and goes back to the start.
    void stop();
    // Playing and not at its end.
    bool playing() const;
    // It reached its end and does not loop. play starts it again from the start.
    bool finished() const;
    void setLoop(bool loop);
    bool loop() const;
    // 0 to 1, times the bus.
    void setVolume(float volume);
    float volume() const;
    // No sound at all: the track is not decoded.
    void setMuted(bool muted);
    bool muted() const;
    void setBus(audio::Bus bus);
    audio::Bus bus() const;
    // To a time from the start, clamped to the clip; the picture there shows at once.
    void seek(double seconds);
    // Seconds from the start of what shows now.
    double time() const;

    // Advances the time by dt (when the sound does not set it) and decodes what is due.
    void update(float dt);

    // The picture due now: width * height RGBA, the top row first. Empty when not open.
    const std::vector<std::uint8_t>& pixels() const;
    // Goes up with every new picture.
    std::uint64_t frameSerial() const;

    // The picture as a texture of that renderer (RenderSystem::createDynamicTexture), made on
    // the first call and brought up to date on each. The pointer lasts until close, open of a
    // file of another size, or releaseTexture. Call it before the scene is drawn.
    Texture* texture(RenderSystem& renderSystem);
    // The texture as it is, without updating it; null when none was made.
    Texture* currentTexture() const;
    // Lets the texture go (forgetTexture first). Before its renderer goes.
    void releaseTexture();

private:
    struct Impl;
    std::unique_ptr<Impl> m;
};

} // namespace mh
