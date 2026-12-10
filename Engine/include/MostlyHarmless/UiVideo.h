#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Video.h"

#include <chrono>
#include <string>

namespace mh
{
class RenderSystem;
}

namespace mh::ui
{

// How a video sits in its widget's rectangle.
enum class VideoFit
{
    // Fills it, stretched to its shape.
    Stretch,
    // Whole, keeping its shape, in the middle; the rest of the rectangle is not drawn.
    Contain,
    // Fills it keeping its shape; what sticks out is cut.
    Cover
};
MH_API const char* videoFitName(VideoFit fit);
// "stretch", "contain" or "cover"; false for anything else.
MH_API bool parseVideoFit(const std::string& name, VideoFit& fit);

// A video in the UI (Video.h): a document widget of type "video", the .mpg in its "video"
// field. It plays by the clock, since a widget is not told how long a frame was, and only
// while the canvas updates it: hide it with pause, or its sound runs ahead of the picture.
// Behaviours reach the stream (play, pause, seek, finished) with stream().
class MH_API VideoWidget : public Widget
{
public:
    VideoWidget();
    ~VideoWidget() override;

    // Opens the file and makes its texture. False when it cannot be read: it then draws
    // nothing.
    bool load(const std::string& file, RenderSystem& renderSystem);
    const std::string& file() const { return m_file; }
    bool loaded() const { return m_stream.isOpen(); }

    VideoStream& stream() { return m_stream; }
    const VideoStream& stream() const { return m_stream; }
    // Starts on the first update. On by default.
    void setAutoplay(bool autoplay) { m_autoplay = autoplay; }
    bool autoplay() const { return m_autoplay; }
    void setFit(VideoFit fit);
    VideoFit fit() const { return m_fit; }

    void onFill(Geometry& g) override;
    void prepareGeometryUpdate() override;

private:
    std::string m_file;
    VideoStream m_stream;
    RenderSystem* m_renderSystem = nullptr;
    bool m_autoplay = true;
    bool m_started = false;
    VideoFit m_fit = VideoFit::Contain;
    std::chrono::steady_clock::time_point m_last;
    bool m_timed = false;
};

} // namespace mh::ui
