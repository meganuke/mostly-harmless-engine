#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Audio.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/Video.h"

#include <string>
#include <vector>

namespace mh
{

class Material;
class RenderSystem;
class Texture;

// A video on the materials of the mesh on its node: a television, a screen, a poster that
// moves (Video.h). The picture goes in the albedo of the GameObject's materials, every one
// or the one at materialSlot, so it takes the scene's light as the rest of the surface; the
// texture they had comes back when the player goes. A material shared with other meshes
// shows the video on all of them: give the screen a material of its own. The sound is 2D, on
// its bus.
//
// It plays while the scene runs, and holds while the world is paused (Scene::setVideosHeld)
// or its node is inactive. In the editor it shows its first picture and does not play.
class MH_API VideoPlayer : public NodeObject
{
public:
    VideoPlayer();
    ~VideoPlayer() override;

    // The .mpg, as a scene has paths. Changing it opens the new one.
    void setClip(std::string clip);
    const std::string& clip() const { return m_clip; }
    // On by default: a screen loops.
    void setLoop(bool loop);
    bool loop() const { return m_loop; }
    // Starts once the scene runs. On by default.
    void setPlayOnLoad(bool playOnLoad) { m_playOnLoad = playOnLoad; }
    bool playOnLoad() const { return m_playOnLoad; }
    // 0 to 1, times the bus.
    void setVolume(float volume);
    float volume() const { return m_volume; }
    void setMuted(bool muted);
    bool muted() const { return m_muted; }
    // Sfx by default.
    void setBus(audio::Bus bus);
    audio::Bus bus() const { return m_bus; }
    // The GameObject material that shows it, from 0; below 0, every one (the default).
    void setMaterialSlot(int slot) { m_materialSlot = slot < -1 ? -1 : slot; }
    int materialSlot() const { return m_materialSlot; }

    void play();
    void pause();
    // Pauses and goes back to the start.
    void stop();
    bool playing() const;
    // It reached its end and does not loop.
    bool finished() const;
    void seek(double seconds);
    double time() const;
    double duration() const;
    // The stream itself, for what the calls above do not cover.
    VideoStream& stream() { return m_stream; }
    const VideoStream& stream() const { return m_stream; }

    // Scene::update while the scene runs.
    void update(float dt);
    // While held it keeps its picture and its sound where they are, and remembers whether
    // it was playing.
    void setHeld(bool held);
    bool held() const { return m_held; }
    // Scene::draw, before the meshes: opens the clip, brings the texture up to date and puts
    // it on the materials. node carries it.
    void prepareDraw(RenderSystem& renderSystem, Node& node);
    // Gives the materials their texture back and lets the video's go. Before the renderer.
    void releaseGpu();

protected:
    void onDetached() override;

private:
    void ensureOpen();
    void restoreMaterials();

    std::string m_clip;
    bool m_loop = true;
    bool m_playOnLoad = true;
    float m_volume = 1.f;
    bool m_muted = false;
    audio::Bus m_bus = audio::Bus::Sfx;
    int m_materialSlot = -1;

    VideoStream m_stream;
    bool m_openTried = false;
    bool m_started = false;
    bool m_held = false;
    bool m_playWhenReleased = false;
    struct Swap
    {
        Material* material = nullptr;
        Texture* previous = nullptr;
    };
    std::vector<Swap> m_swaps;
};

} // namespace mh
