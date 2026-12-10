#include "MostlyHarmless/VideoPlayer.h"

#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Texture.h"

#include <algorithm>

namespace mh
{

VideoPlayer::VideoPlayer()
    : NodeObject(NodeObjectKind::VideoPlayer)
{
}

VideoPlayer::~VideoPlayer()
{
    restoreMaterials();
}

void VideoPlayer::setClip(std::string clip)
{
    if (clip == m_clip)
    {
        return;
    }
    m_clip = std::move(clip);
    m_openTried = false;
    m_started = false;
    restoreMaterials();
    m_stream.close();
}

void VideoPlayer::setLoop(bool loop)
{
    m_loop = loop;
    m_stream.setLoop(loop);
}

void VideoPlayer::setVolume(float volume)
{
    m_volume = std::clamp(volume, 0.f, 1.f);
    m_stream.setVolume(m_volume);
}

void VideoPlayer::setMuted(bool muted)
{
    m_muted = muted;
    m_stream.setMuted(muted);
}

void VideoPlayer::setBus(audio::Bus bus)
{
    m_bus = bus;
    m_stream.setBus(bus);
}

void VideoPlayer::ensureOpen()
{
    if (m_openTried || m_clip.empty())
    {
        return;
    }
    m_openTried = true;
    m_stream.setLoop(m_loop);
    m_stream.setVolume(m_volume);
    m_stream.setMuted(m_muted);
    m_stream.setBus(m_bus);
    m_stream.open(m_clip);
}

void VideoPlayer::play()
{
    ensureOpen();
    m_started = true;
    if (m_held)
    {
        m_playWhenReleased = true;
        return;
    }
    m_stream.play();
}

void VideoPlayer::pause()
{
    m_started = true;
    m_playWhenReleased = false;
    m_stream.pause();
}

void VideoPlayer::stop()
{
    m_started = true;
    m_playWhenReleased = false;
    m_stream.stop();
}

bool VideoPlayer::playing() const
{
    return m_stream.playing() || (m_held && m_playWhenReleased);
}

bool VideoPlayer::finished() const
{
    return m_stream.finished();
}

void VideoPlayer::seek(double seconds)
{
    ensureOpen();
    m_stream.seek(seconds);
}

double VideoPlayer::time() const
{
    return m_stream.time();
}

double VideoPlayer::duration() const
{
    return m_stream.duration();
}

void VideoPlayer::update(float dt)
{
    ensureOpen();
    if (!m_started && m_playOnLoad && m_stream.isOpen())
    {
        play();
    }
    if (!m_held)
    {
        m_stream.update(dt);
    }
}

void VideoPlayer::setHeld(bool held)
{
    if (held == m_held)
    {
        return;
    }
    m_held = held;
    if (held)
    {
        m_playWhenReleased = m_stream.playing();
        m_stream.pause();
    }
    else if (m_playWhenReleased)
    {
        m_playWhenReleased = false;
        m_stream.play();
    }
}

void VideoPlayer::prepareDraw(RenderSystem& renderSystem, Node& node)
{
    ensureOpen();
    Texture* texture = m_stream.isOpen() ? m_stream.texture(renderSystem) : nullptr;
    GameObject* gameObject = nullptr;
    for (const auto& object : node.objects())
    {
        if (object && object->asGameObject())
        {
            gameObject = object->asGameObject();
            break;
        }
    }
    std::vector<Material*> wanted;
    if (texture && gameObject)
    {
        const std::vector<Material*>& materials = gameObject->materials();
        for (std::size_t i = 0; i < materials.size(); ++i)
        {
            if (materials[i] && (m_materialSlot < 0 || static_cast<std::size_t>(m_materialSlot) == i) &&
                std::find(wanted.begin(), wanted.end(), materials[i]) == wanted.end())
            {
                wanted.push_back(materials[i]);
            }
        }
    }
    // Materials no longer shown on (another slot, another mesh) get their texture back.
    for (auto it = m_swaps.begin(); it != m_swaps.end();)
    {
        if (std::find(wanted.begin(), wanted.end(), it->material) == wanted.end())
        {
            if (it->material->albedo() == m_stream.currentTexture())
            {
                it->material->setAlbedo(it->previous);
            }
            it = m_swaps.erase(it);
        }
        else
        {
            ++it;
        }
    }
    for (Material* material : wanted)
    {
        const bool known = std::any_of(m_swaps.begin(), m_swaps.end(), [&](const Swap& swap) {
            return swap.material == material;
        });
        if (!known)
        {
            m_swaps.push_back({material, material->albedo()});
        }
        if (material->albedo() != texture)
        {
            material->setAlbedo(texture);
        }
    }
}

void VideoPlayer::restoreMaterials()
{
    Texture* texture = m_stream.currentTexture();
    for (const Swap& swap : m_swaps)
    {
        if (swap.material && swap.material->albedo() == texture)
        {
            swap.material->setAlbedo(swap.previous);
        }
    }
    m_swaps.clear();
}

void VideoPlayer::releaseGpu()
{
    restoreMaterials();
    m_stream.releaseTexture();
}

void VideoPlayer::onDetached()
{
    releaseGpu();
    m_stream.pause();
}

} // namespace mh
