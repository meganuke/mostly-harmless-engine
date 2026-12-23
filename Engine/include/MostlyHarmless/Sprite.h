#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Mesh.h"
#include "MostlyHarmless/NodeObject.h"
#include "MostlyHarmless/ParticleEmitter.h"
#include "MostlyHarmless/Vector3.h"

#include <string>
#include <vector>

namespace mh
{

class RenderSystem;
class Texture;
struct Matrix4;

// A message a clip publishes when it comes to one of its frames (Sprite::update).
struct SpriteClipEvent
{
    // Counted from the clip's first frame, 0 for it.
    int frame = 0;
    std::string message;
};

struct SpriteClip
{
    std::string name;
    int startFrame = 0;
    int frameCount = 1;
    // Frames a second while this clip plays. 0: the sprite's.
    float fps = 0.f;
    // Whether it starts over at its end: 1 it does, 0 it plays once, -1 as the sprite says.
    int loop = -1;
    // What it tells the node as it plays.
    std::vector<SpriteClipEvent> events;
};

// Single-pass sprite effects. Up to three stack, with one shared color.
enum class SpriteFx : int
{
    None = 0,
    Glow = 1,
    Fade = 2,
    Outline = 3,
    AlphaOutline = 4,
    InnerOutline = 5,
    Hue = 6,
    Hit = 7,
    Negative = 8,
    Pixelate = 9,
    Greyscale = 10,
    Posterize = 11,
    Blur = 12,
    MotionBlur = 13,
    Ghost = 14,
    Hologram = 15,
    Chromatic = 16,
    Glitch = 17,
    Flicker = 18,
    Shadow = 19,
    Shine = 20,
    Contrast = 21,
    AlphaCutoff = 22,
    AlphaRound = 23,
    Gradient = 24,
    Wave = 25,
    RoundWave = 26,
    Offset = 27,
    Clip = 28,
    RadialClip = 29,
    Scroll = 30,
    Zoom = 31,
    Distort = 32,
    Warp = 33,
    Twist = 34,
    Rotate = 35,
    FishEye = 36,
    Pinch = 37,
    Shake = 38,
    Polar = 39,
    Wind = 40,
    HandDrawn = 41,
    ChangeColor = 42
};

struct SpriteFxOp
{
    SpriteFx id = SpriteFx::None;
    float amount = 1.f;
    float speed = 1.f;
};

class MH_API Sprite : public NodeObject
{
public:
    Sprite();

    void setTextureFile(std::string file) { m_textureFile = std::move(file); }
    const std::string& textureFile() const { return m_textureFile; }

    void setShading(ParticleShading shading) { m_shading = shading; }
    ParticleShading shading() const { return m_shading; }

    void setBillboard(bool enabled) { m_billboard = enabled; }
    bool billboard() const { return m_billboard; }

    // 0 keeps distance sorting. Any other value sorts this sprite with other ordered sprites.
    // Higher draws in front. Y sort, inside one order, draws a higher world Y behind.
    void setSortingOrder(int order)
    {
        if (order < -100000)
        {
            order = -100000;
        }
        if (order > 100000)
        {
            order = 100000;
        }
        m_sortingOrder = order;
    }
    int sortingOrder() const { return m_sortingOrder; }
    void setYSort(bool enabled) { m_ySort = enabled; }
    bool ySort() const { return m_ySort; }

    void setSize(float size) { m_size = size; }
    float size() const { return m_size; }

    // 0 keeps Size on both axes. Otherwise the texture's pixel size sets the quad:
    // width = (texWidth / pixelsPerUnit) * size, and the same for height. Z stays Size.
    void setPixelsPerUnit(float pixelsPerUnit)
    {
        if (pixelsPerUnit < 0.f)
        {
            pixelsPerUnit = 0.f;
        }
        else if (pixelsPerUnit > 0.f && pixelsPerUnit < 1.f)
        {
            pixelsPerUnit = 1.f;
        }
        m_pixelsPerUnit = pixelsPerUnit;
    }
    float pixelsPerUnit() const { return m_pixelsPerUnit; }
    void setCrisp(bool enabled) { m_crisp = enabled; }
    bool crisp() const { return m_crisp; }

    // A second texture, a lit pass, and a UI mask are not in this set.
    static constexpr int kFxCount = 43;
    static constexpr int kMaxSpriteFx = 3;
    static SpriteFx fxFromName(const char* name);
    static const char* fxName(SpriteFx id);
    bool setFx(int slot, SpriteFx id, float amount, float speed);
    void clearFx();
    const SpriteFxOp* fxAt(int slot) const;
    void setFxColor(const vector3& color) { m_fxColor = color; }
    const vector3& fxColor() const { return m_fxColor; }
    bool hasFx() const;
    void worldSize(int texWidth, int texHeight, float& outWidth, float& outHeight) const
    {
        const float size = m_size <= 0.f ? 1.f : m_size;
        if (m_pixelsPerUnit >= 1.f && texWidth > 0 && texHeight > 0)
        {
            outWidth = (static_cast<float>(texWidth) / m_pixelsPerUnit) * size;
            outHeight = (static_cast<float>(texHeight) / m_pixelsPerUnit) * size;
            return;
        }
        outWidth = size;
        outHeight = size;
    }

    void setColor(const vector3& color) { m_color = color; }
    const vector3& color() const { return m_color; }

    // The point of the picture that is at the node, as a share of its width and height
    // from its bottom-left corner: 0.5, 0.5 its middle (the default), 0.5, 0 the middle of
    // its bottom edge (a character's feet), 0, 0 its bottom-left corner. It is a point of
    // the picture: flipped, the sprite turns over about it. Each is held to -8..9.
    void setPivot(float x, float y);
    float pivotX() const { return m_pivotX; }
    float pivotY() const { return m_pivotY; }

    void setFlipX(bool flip) { m_flipX = flip; m_uvDirty = true; }
    bool flipX() const { return m_flipX; }
    void setFlipY(bool flip) { m_flipY = flip; m_uvDirty = true; }
    bool flipY() const { return m_flipY; }

    void setColumns(int columns);
    int columns() const { return m_columns; }
    void setRows(int rows);
    int rows() const { return m_rows; }
    void setStartFrame(int frame);
    int startFrame() const { return m_startFrame; }
    void setFrameCount(int count);
    int frameCount() const { return m_frameCount; }
    void setFps(float fps) { m_fps = fps; }
    float fps() const { return m_fps; }
    void setLoop(bool loop) { m_loop = loop; }
    bool loop() const { return m_loop; }

    // Named ranges on this sheet. Play copies one range into the live start and count.
    // A clip plays at the sprite's fps and loop unless it has its own (SpriteClip::fps,
    // SpriteClip::loop). At most kMaxClips, names at most kMaxClipName.
    static constexpr int kMaxClips = 32;
    static constexpr int kMaxClipName = 64;
    // A clip's events: at most kMaxClipEvents, messages at most kMaxClipName long.
    static constexpr int kMaxClipEvents = 16;
    // Makes the clip, or changes the range of the one of that name, whose fps, loop and
    // events stay as they were.
    bool setClip(const std::string& name, int startFrame, int frameCount);
    // The same with all a clip has: its own fps and loop and its events. An event with no
    // message, or past the clip's last frame, is left out.
    bool setClip(const SpriteClip& clip);
    bool removeClip(const std::string& name);
    void setClips(std::vector<SpriteClip> clips);
    bool playClip(const std::string& name);
    void clearActiveClip() { m_clip.clear(); }
    // What it plays at now: the clip's own when it has one, else the sprite's.
    float playingFps() const;
    bool playingLoop() const;
    const std::string& clip() const { return m_clip; }
    int clipCount() const { return static_cast<int>(m_clips.size()); }
    const SpriteClip* clipAt(int index) const;

    void play() { m_playing = true; }
    void stop() { m_playing = false; }
    bool playing() const { return m_playing; }
    void setPlaying(bool playing) { m_playing = playing; }
    void setFrame(int frame);
    int frame() const { return m_frame; }

    // Advances the frame. It also tells the node what happens, on its own bus
    // (Node::local, EventBus.h), each with "clip" (the clip's name, "" for none) and
    // "frame" (counted from the range's first):
    // - a clip's events, each as the clip comes to its frame: the first frame's at the
    //   first update after the clip starts, and those of every frame a long update passes
    //   over, in order, a whole round at most;
    // - kFinishedMessage when what plays once comes to its end and stops.
    // They are published once the sprite is as the update leaves it, so a handler may
    // play another clip.
    void update(float dt);
    static constexpr const char* kFinishedMessage = "spriteFinished";
    void submit(RenderSystem& renderSystem, Texture* texture, const Matrix4& view);

private:
    void ensureQuad(RenderSystem& renderSystem);
    void applyUvs();
    Matrix4 worldMatrix(const Matrix4& view, float widthScale, float heightScale) const;
    void forgetClipIfRangeDrifted();
    static void clampClipRange(int& startFrame, int& frameCount);
    const SpriteClip* activeClip() const;

    std::string m_textureFile;
    ParticleShading m_shading = ParticleShading::Alpha;
    bool m_billboard = true;
    int m_sortingOrder = 0;
    bool m_ySort = false;
    float m_size = 1.f;
    float m_pixelsPerUnit = 0.f;
    bool m_crisp = false;
    SpriteFxOp m_fx[kMaxSpriteFx]{};
    vector3 m_fxColor{1.f, 1.f, 1.f};
    vector3 m_color{1.f, 1.f, 1.f};
    bool m_flipX = false;
    bool m_flipY = false;
    int m_columns = 1;
    int m_rows = 1;
    int m_startFrame = 0;
    int m_frameCount = 1;
    std::vector<SpriteClip> m_clips;
    std::string m_clip;
    float m_fps = 12.f;
    bool m_loop = true;
    bool m_playing = true;
    int m_frame = 0;
    float m_time = 0.f;
    bool m_uvDirty = true;
    Mesh m_quad;
    bool m_quadReady = false;
    float m_pivotX = 0.5f;
    float m_pivotY = 0.5f;
    // How many frames on from the start of what plays the events have been told for; -1
    // before the first.
    int m_firedStep = -1;
};

} // namespace mh
