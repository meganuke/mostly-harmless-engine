#include "MostlyHarmless/Sprite.h"

#include "MostlyHarmless/EventBus.h"
#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Types.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace mh
{

Sprite::Sprite()
    : NodeObject(NodeObjectKind::Sprite)
{
}

namespace
{

const char* kFxNames[] = {
    "none",        "glow",      "fade",        "outline",   "alphaOutline", "innerOutline", "hue",
    "hit",         "negative",  "pixelate",    "greyscale", "posterize",    "blur",         "motionBlur",
    "ghost",       "hologram",  "chromatic",   "glitch",    "flicker",      "shadow",       "shine",
    "contrast",    "alphaCutoff", "alphaRound", "gradient", "wave",         "roundWave",    "offset",
    "clip",        "radialClip", "scroll",     "zoom",      "distort",      "warp",         "twist",
    "rotate",      "fishEye",   "pinch",       "shake",     "polar",        "wind",         "handDrawn",
    "changeColor",
};

static_assert(
    sizeof(kFxNames) / sizeof(kFxNames[0]) == static_cast<std::size_t>(Sprite::kFxCount),
    "sprite fx name count");

} // namespace

SpriteFx Sprite::fxFromName(const char* name)
{
    if (!name || !name[0])
    {
        return SpriteFx::None;
    }
    for (int i = 0; i < kFxCount; ++i)
    {
        if (std::strcmp(kFxNames[i], name) == 0)
        {
            return static_cast<SpriteFx>(i);
        }
    }
    return SpriteFx::None;
}

const char* Sprite::fxName(SpriteFx id)
{
    const int index = static_cast<int>(id);
    if (index < 0 || index >= kFxCount)
    {
        return kFxNames[0];
    }
    return kFxNames[index];
}

bool Sprite::setFx(int slot, SpriteFx id, float amount, float speed)
{
    if (slot < 0 || slot >= kMaxSpriteFx)
    {
        return false;
    }
    const int index = static_cast<int>(id);
    if (index < 0 || index >= kFxCount)
    {
        return false;
    }
    if (amount < 0.f)
    {
        amount = 0.f;
    }
    if (amount > 1.f)
    {
        amount = 1.f;
    }
    if (speed < 0.f)
    {
        speed = 0.f;
    }
    if (speed > 8.f)
    {
        speed = 8.f;
    }
    m_fx[slot].id = id;
    m_fx[slot].amount = amount;
    m_fx[slot].speed = speed;
    return true;
}

void Sprite::clearFx()
{
    for (SpriteFxOp& op : m_fx)
    {
        op = {};
        op.amount = 1.f;
        op.speed = 1.f;
    }
    m_fxColor = {1.f, 1.f, 1.f};
}

const SpriteFxOp* Sprite::fxAt(int slot) const
{
    if (slot < 0 || slot >= kMaxSpriteFx)
    {
        return nullptr;
    }
    return &m_fx[slot];
}

bool Sprite::hasFx() const
{
    for (const SpriteFxOp& op : m_fx)
    {
        if (op.id != SpriteFx::None && op.amount > 0.f)
        {
            return true;
        }
    }
    return false;
}

void Sprite::setPivot(float x, float y)
{
    // A number that is not one leaves the middle.
    x = x == x ? std::clamp(x, -8.f, 9.f) : 0.5f;
    y = y == y ? std::clamp(y, -8.f, 9.f) : 0.5f;
    if (x == m_pivotX && y == m_pivotY)
    {
        return;
    }
    m_pivotX = x;
    m_pivotY = y;
    m_uvDirty = true;
}

const SpriteClip* Sprite::activeClip() const
{
    if (m_clip.empty())
    {
        return nullptr;
    }
    for (const SpriteClip& clip : m_clips)
    {
        if (clip.name == m_clip)
        {
            return &clip;
        }
    }
    return nullptr;
}

float Sprite::playingFps() const
{
    const SpriteClip* clip = activeClip();
    return clip && clip->fps > 0.f ? clip->fps : m_fps;
}

bool Sprite::playingLoop() const
{
    const SpriteClip* clip = activeClip();
    return clip && clip->loop >= 0 ? clip->loop != 0 : m_loop;
}

void Sprite::setColumns(int columns)
{
    m_columns = std::max(1, columns);
    m_uvDirty = true;
}

void Sprite::setRows(int rows)
{
    m_rows = std::max(1, rows);
    m_uvDirty = true;
}

void Sprite::clampClipRange(int& startFrame, int& frameCount)
{
    if (startFrame < 0)
    {
        startFrame = 0;
    }
    if (startFrame > 4096)
    {
        startFrame = 4096;
    }
    if (frameCount < 1)
    {
        frameCount = 1;
    }
    if (frameCount > 4096)
    {
        frameCount = 4096;
    }
}

void Sprite::setStartFrame(int frame)
{
    if (m_startFrame == frame)
    {
        return;
    }
    m_startFrame = frame;
    m_uvDirty = true;
    forgetClipIfRangeDrifted();
}

void Sprite::setFrameCount(int count)
{
    count = std::max(1, count);
    if (m_frameCount == count)
    {
        return;
    }
    m_frameCount = count;
    m_uvDirty = true;
    forgetClipIfRangeDrifted();
}

void Sprite::forgetClipIfRangeDrifted()
{
    if (m_clip.empty())
    {
        return;
    }
    for (const SpriteClip& clip : m_clips)
    {
        if (clip.name == m_clip)
        {
            if (clip.startFrame != m_startFrame || clip.frameCount != m_frameCount)
            {
                m_clip.clear();
            }
            return;
        }
    }
    m_clip.clear();
}

bool Sprite::setClip(const std::string& name, int startFrame, int frameCount)
{
    if (name.empty() || static_cast<int>(name.size()) > kMaxClipName)
    {
        return false;
    }
    clampClipRange(startFrame, frameCount);
    for (SpriteClip& clip : m_clips)
    {
        if (clip.name != name)
        {
            continue;
        }
        clip.startFrame = startFrame;
        clip.frameCount = frameCount;
        if (m_clip == name)
        {
            m_startFrame = startFrame;
            m_frameCount = frameCount;
            m_frame = startFrame;
            m_time = 0.f;
            m_firedStep = -1;
            m_playing = true;
            m_uvDirty = true;
        }
        return true;
    }
    if (static_cast<int>(m_clips.size()) >= kMaxClips)
    {
        return false;
    }
    SpriteClip clip;
    clip.name = name;
    clip.startFrame = startFrame;
    clip.frameCount = frameCount;
    m_clips.push_back(std::move(clip));
    return true;
}

bool Sprite::setClip(const SpriteClip& clip)
{
    if (!setClip(clip.name, clip.startFrame, clip.frameCount))
    {
        return false;
    }
    for (SpriteClip& mine : m_clips)
    {
        if (mine.name != clip.name)
        {
            continue;
        }
        mine.fps = clip.fps == clip.fps && clip.fps > 0.f ? clip.fps : 0.f;
        mine.loop = clip.loop < 0 ? -1 : (clip.loop != 0 ? 1 : 0);
        mine.events.clear();
        for (const SpriteClipEvent& event : clip.events)
        {
            if (event.message.empty() || static_cast<int>(event.message.size()) > kMaxClipName || event.frame < 0 ||
                event.frame >= mine.frameCount || static_cast<int>(mine.events.size()) >= kMaxClipEvents)
            {
                continue;
            }
            mine.events.push_back(event);
        }
        break;
    }
    return true;
}

bool Sprite::removeClip(const std::string& name)
{
    for (auto it = m_clips.begin(); it != m_clips.end(); ++it)
    {
        if (it->name != name)
        {
            continue;
        }
        m_clips.erase(it);
        if (m_clip == name)
        {
            m_clip.clear();
        }
        return true;
    }
    return false;
}

void Sprite::setClips(std::vector<SpriteClip> clips)
{
    m_clips.clear();
    for (SpriteClip& clip : clips)
    {
        if (clip.name.empty() || static_cast<int>(clip.name.size()) > kMaxClipName)
        {
            continue;
        }
        clampClipRange(clip.startFrame, clip.frameCount);
        bool replaced = false;
        for (SpriteClip& existing : m_clips)
        {
            if (existing.name != clip.name)
            {
                continue;
            }
            replaced = true;
            break;
        }
        if (replaced || static_cast<int>(m_clips.size()) < kMaxClips)
        {
            // Through setClip, which holds the clip's own fps, loop and events to what they may be.
            const std::string playing = m_clip;
            m_clip.clear();
            setClip(clip);
            m_clip = playing;
        }
    }
    forgetClipIfRangeDrifted();
}

bool Sprite::playClip(const std::string& name)
{
    for (const SpriteClip& clip : m_clips)
    {
        if (clip.name != name)
        {
            continue;
        }
        m_startFrame = clip.startFrame;
        m_frameCount = clip.frameCount;
        m_frame = clip.startFrame;
        m_time = 0.f;
        m_firedStep = -1;
        m_playing = true;
        m_clip = name;
        m_uvDirty = true;
        return true;
    }
    return false;
}

const SpriteClip* Sprite::clipAt(int index) const
{
    if (index < 0 || index >= static_cast<int>(m_clips.size()))
    {
        return nullptr;
    }
    return &m_clips[static_cast<std::size_t>(index)];
}

void Sprite::setFrame(int frame)
{
    const int last = m_startFrame + m_frameCount - 1;
    m_frame = std::max(m_startFrame, std::min(frame, last));
    m_uvDirty = true;
}

void Sprite::ensureQuad(RenderSystem& renderSystem)
{
    if (m_quadReady)
    {
        return;
    }
    renderSystem.makeUnitQuadMesh(m_quad);
    m_quadReady = true;
    m_uvDirty = true;
}

void Sprite::applyUvs()
{
    if (!m_quadReady || !m_uvDirty)
    {
        return;
    }
    const int cols = std::max(1, m_columns);
    const int rows = std::max(1, m_rows);
    const int frames = std::max(1, m_frameCount);
    int local = m_frame - m_startFrame;
    if (local < 0)
    {
        local = 0;
    }
    if (local >= frames)
    {
        local = frames - 1;
    }
    const int index = m_startFrame + local;
    const int col = index % cols;
    int row = index / cols;
    if (row >= rows)
    {
        row = rows - 1;
    }
    const float tw = 1.f / static_cast<float>(cols);
    const float th = 1.f / static_cast<float>(rows);
    float u0 = static_cast<float>(col) * tw;
    float u1 = u0 + tw;
    // v=0 is the top row of the PNG. The quad's top edge (y=+0.5) carries the smaller v.
    float v1 = static_cast<float>(row) * th;
    float v0 = v1 + th;
    if (m_flipX)
    {
        std::swap(u0, u1);
    }
    if (m_flipY)
    {
        std::swap(v0, v1);
    }

    std::vector<Vertex> vertices(m_quad.vertexCount());
    if (m_quad.vertexCount() >= 4)
    {
        std::memcpy(vertices.data(), m_quad.vertices(), sizeof(Vertex) * m_quad.vertexCount());
        vertices[0].texCoord = {u0, v0};
        vertices[1].texCoord = {u1, v0};
        vertices[2].texCoord = {u1, v1};
        vertices[3].texCoord = {u0, v1};
        // The pivot is a point of the picture, so it goes to the other side with a flip.
        const float left = -(m_flipX ? 1.f - m_pivotX : m_pivotX);
        const float bottom = -(m_flipY ? 1.f - m_pivotY : m_pivotY);
        vertices[0].position = {left, bottom, 0.f};
        vertices[1].position = {left + 1.f, bottom, 0.f};
        vertices[2].position = {left + 1.f, bottom + 1.f, 0.f};
        vertices[3].position = {left, bottom + 1.f, 0.f};
        m_quad.setVertices(std::move(vertices));
    }
    m_uvDirty = false;
}

void Sprite::update(float dt)
{
    if (dt < 0.f)
    {
        dt = 0.f;
    }
    const SpriteClip* clip = activeClip();
    const float fps = clip && clip->fps > 0.f ? clip->fps : m_fps;
    const bool loop = clip && clip->loop >= 0 ? clip->loop != 0 : m_loop;
    if (!m_playing || fps <= 0.f)
    {
        return;
    }
    // What it tells the node, kept until the sprite is as this update leaves it: a handler
    // may play another clip, or change the clips.
    struct Told
    {
        std::string message;
        int frame = 0;
    };
    std::vector<Told> told;
    const std::string playing = m_clip;
    const auto tell = [&told, clip](int frame) {
        for (std::size_t e = 0; clip && e < clip->events.size(); ++e)
        {
            if (clip->events[e].frame == frame)
            {
                told.push_back({clip->events[e].message, frame});
            }
        }
    };
    const int count = std::max(1, m_frameCount);
    if (m_firedStep < 0)
    {
        // The first frame is shown from the moment the clip starts.
        tell(0);
        m_firedStep = 0;
    }
    // One frame that loops has nowhere to go. One frame that plays once ends when its time
    // is up, as the last frame of a longer clip does.
    if (count > 1 || !loop)
    {
        m_time += dt;
        const int total = std::max(0, static_cast<int>(m_time * fps));
        // Every frame it came to since the last update, a whole round of them at most.
        // What plays once has no frame past its last.
        const int last = loop ? total : std::min(total, count - 1);
        for (int step = std::max(m_firedStep + 1, last - count + 1); step <= last; ++step)
        {
            tell(loop ? step % count : step);
        }
        m_firedStep = total;
        int local = total;
        bool finished = false;
        if (loop)
        {
            local %= count;
        }
        else if (local >= count)
        {
            local = count - 1;
            m_playing = false;
            finished = true;
        }
        const int next = m_startFrame + local;
        if (next != m_frame)
        {
            m_frame = next;
            m_uvDirty = true;
        }
        if (finished)
        {
            told.push_back({kFinishedMessage, local});
        }
    }
    // A handler may destroy the node, and this sprite with it: from the first message on,
    // nothing of either is read but what was kept before, and the rest are not told.
    Node* owner = told.empty() ? nullptr : node();
    Scene* scene = owner ? owner->scene() : nullptr;
    const std::uint32_t generation = owner ? owner->generation() : 0;
    for (std::size_t i = 0; owner && i < told.size(); ++i)
    {
        owner->local().publish(told[i].message, EventArgs().set("clip", playing).set("frame", told[i].frame));
        if (scene && !scene->isLive(owner, generation))
        {
            return;
        }
    }
}

Matrix4 Sprite::worldMatrix(const Matrix4& view, float widthScale, float heightScale) const
{
    const Node* owner = node();
    const Matrix4 nodeWorld = owner ? owner->worldMatrix() : Matrix4::identity();
    const float size = m_size <= 0.f ? 1.f : m_size;
    if (widthScale <= 0.f)
    {
        widthScale = size;
    }
    if (heightScale <= 0.f)
    {
        heightScale = size;
    }
    if (!m_billboard)
    {
        Matrix4 world = nodeWorld;
        world.m[0] *= widthScale;
        world.m[1] *= widthScale;
        world.m[2] *= widthScale;
        world.m[4] *= heightScale;
        world.m[5] *= heightScale;
        world.m[6] *= heightScale;
        world.m[8] *= size;
        world.m[9] *= size;
        world.m[10] *= size;
        return world;
    }

    const Matrix4 camera = view.inverse();
    vector3 scale{1.f, 1.f, 1.f};
    if (owner)
    {
        scale = owner->scale();
    }
    const float sx = widthScale * scale.x;
    const float sy = heightScale * scale.y;
    const float sz = size * scale.z;
    Matrix4 world = Matrix4::identity();
    world.m[0] = camera.m[0] * sx;
    world.m[1] = camera.m[1] * sx;
    world.m[2] = camera.m[2] * sx;
    world.m[4] = camera.m[4] * sy;
    world.m[5] = camera.m[5] * sy;
    world.m[6] = camera.m[6] * sy;
    world.m[8] = camera.m[8] * sz;
    world.m[9] = camera.m[9] * sz;
    world.m[10] = camera.m[10] * sz;
    world.m[12] = nodeWorld.m[12];
    world.m[13] = nodeWorld.m[13];
    world.m[14] = nodeWorld.m[14];
    return world;
}

void Sprite::submit(RenderSystem& renderSystem, Texture* texture, const Matrix4& view)
{
    ensureQuad(renderSystem);
    applyUvs();
    if (m_quad.indexCount() == 0)
    {
        return;
    }
    const float color[4] = {m_color.x, m_color.y, m_color.z, 1.f};
    float widthScale = 1.f;
    float heightScale = 1.f;
    worldSize(texture ? texture->width() : 0, texture ? texture->height() : 0, widthScale, heightScale);
    const Matrix4 world = worldMatrix(view, widthScale, heightScale);
    SpriteFxBlock fx{};
    int fxCount = 0;
    for (const SpriteFxOp& op : m_fx)
    {
        if (op.id == SpriteFx::None || op.amount <= 0.f || fxCount >= kMaxSpriteFx)
        {
            continue;
        }
        fx.op[fxCount][0] = static_cast<float>(static_cast<int>(op.id));
        fx.op[fxCount][1] = op.amount;
        fx.op[fxCount][2] = op.speed;
        ++fxCount;
    }
    fx.color[0] = m_fxColor.x;
    fx.color[1] = m_fxColor.y;
    fx.color[2] = m_fxColor.z;
    fx.color[3] = static_cast<float>(fxCount);
    const bool fxOn = fxCount > 0;
    if (m_shading == ParticleShading::Opaque)
    {
        renderSystem.drawForward(
            m_quad, texture, world, 0, m_quad.indexCount(), color, fxOn ? "sprite_fx" : nullptr);
    }
    else
    {
        const bool multiply = m_shading == ParticleShading::Multiply;
        const TransparentBlend blend = multiply ? TransparentBlend::Multiply
                                       : (m_shading == ParticleShading::Additive) ? TransparentBlend::Additive
                                                                                  : TransparentBlend::Alpha;
        const char* shader = fxOn ? "sprite_fx" : (multiply ? "particle_multiply" : nullptr);
        renderSystem.drawTransparent(
            m_quad,
            texture,
            world,
            0,
            m_quad.indexCount(),
            blend,
            color,
            shader,
            nullptr,
            0,
            fxOn ? false : renderSystem.isLowFrequency(world, m_quad.bounds()));
    }
    if (fxOn)
    {
        renderSystem.tagSpriteFx(fx);
    }
    if (m_sortingOrder != 0 || m_ySort)
    {
        renderSystem.tagTransparentOrder(m_sortingOrder, m_ySort ? world.m[13] : 0.f);
    }
}

} // namespace mh
