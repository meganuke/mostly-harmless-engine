#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/Vector3.h"
#include "MostlyHarmless/Video.h"

#include <functional>
#include <memory>
#include <string>

namespace mh
{

class Input;
class InputMap;
class RenderSystem;
class Texture;

struct CutsceneOptions
{
    // A press skips it (see CutscenePlayer). Off: it plays to its end.
    bool skippable = true;
    // Seconds before a press skips, so a key held from before does not.
    float skipDelay = 0.5f;
    // The input action that skips it, when the project has one (input.json).
    std::string skipAction = "skip";
    // 0 to 1, times the bus.
    float volume = 1.f;
    audio::Bus bus = audio::Bus::Music;
    // The world and its behaviours stand still while it plays; session behaviours go on.
    bool pauseWorld = true;
    // Round the picture, when its shape is not the window's.
    vector3 background{0.f, 0.f, 0.f};
};

// A video over the whole game: an intro, a scene between levels (Video.h). The game owns one
// and behaviours reach it through Session::cutscene. It is drawn last, over the scene and
// every canvas, whole and in the middle of the window, on the background colour.
//
// It is skipped with the skip action, Escape, Return or Space, a click, or the A, B or
// Start button of a gamepad, once skipDelay has passed. When it ends, by itself or skipped,
// the callback given to play is called with whether it was skipped, from the game's update.
class MH_API CutscenePlayer
{
public:
    CutscenePlayer();
    ~CutscenePlayer();
    CutscenePlayer(const CutscenePlayer&) = delete;
    CutscenePlayer& operator=(const CutscenePlayer&) = delete;

    // Starts a .mpg, ending the one playing (its callback is called, as skipped). False, with
    // the callback not called, when the file cannot be read.
    bool play(
        const std::string& clip,
        const CutsceneOptions& options = {},
        std::function<void(bool skipped)> onFinished = {});
    // Ends it now, as skipped.
    void stop();
    bool playing() const { return m_playing; }
    // Playing, and asked to stop the world.
    bool pausesWorld() const { return m_playing && m_options.pauseWorld; }
    const std::string& clip() const { return m_clip; }
    const CutsceneOptions& options() const { return m_options; }
    double time() const;
    double duration() const;
    VideoStream& stream() { return m_stream; }
    const VideoStream& stream() const { return m_stream; }

    // The game, every frame, paused or not: advances it and skips on a press. Either input
    // may be null.
    void update(float dt, const InputMap* actions, const Input* device);
    // The game, after update and before the frame: brings the texture up to date (nothing is
    // made on the GPU while a frame is drawn).
    void prepare(RenderSystem& renderSystem);
    // The game, after every canvas: the picture over everything. width and height are the
    // window's, in pixels.
    void submit(RenderSystem& renderSystem, int width, int height);
    // Lets its textures go. Before the renderer goes.
    void releaseGpu();

private:
    void finish(bool skipped);
    bool skipPressed(const InputMap* actions, const Input* device) const;

    VideoStream m_stream;
    std::string m_clip;
    CutsceneOptions m_options;
    std::function<void(bool)> m_onFinished;
    bool m_playing = false;
    float m_elapsed = 0.f;
    Mesh m_back;
    Mesh m_picture;
    // 1 x 1 white, for the background, and the renderer that made it.
    std::unique_ptr<Texture> m_white;
    RenderSystem* m_whiteRenderer = nullptr;
};

} // namespace mh
