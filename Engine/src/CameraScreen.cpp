#include "MostlyHarmless/CameraScreen.h"

#include "MostlyHarmless/GameObject.h"
#include "MostlyHarmless/Image.h"
#include "MostlyHarmless/Jobs.h"
#include "MostlyHarmless/Material.h"
#include "MostlyHarmless/Node.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/Scene.h"
#include "MostlyHarmless/Texture.h"

#include <algorithm>
#include <cstring>

namespace mh
{

namespace
{

// A picture brought to another size: each pixel of `out` is the mean of the pixels of `in`
// it covers, or the one nearest to it where it covers less than one. Opaque.
void resample(const Image& in, int width, int height, std::vector<std::uint8_t>& out)
{
    out.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u);
    if (in.width == width && in.height == height)
    {
        std::memcpy(out.data(), in.pixels.data(), out.size());
        for (std::size_t i = 3; i < out.size(); i += 4)
        {
            out[i] = 255;
        }
        return;
    }
    const std::uint8_t* source = in.pixels.data();
    const int sourceWidth = in.width;
    const int sourceHeight = in.height;
    std::uint8_t* target = out.data();
    parallelFor(static_cast<std::uint32_t>(height), 16, [=](std::uint32_t begin, std::uint32_t end, unsigned) {
        for (std::uint32_t y = begin; y < end; ++y)
        {
            const int top = static_cast<int>(static_cast<std::int64_t>(y) * sourceHeight / height);
            const int bottom = std::max(top + 1, static_cast<int>((static_cast<std::int64_t>(y) + 1) * sourceHeight / height));
            std::uint8_t* row = target + static_cast<std::size_t>(y) * static_cast<std::size_t>(width) * 4u;
            for (int x = 0; x < width; ++x)
            {
                const int left = static_cast<int>(static_cast<std::int64_t>(x) * sourceWidth / width);
                const int right = std::max(left + 1, static_cast<int>((static_cast<std::int64_t>(x) + 1) * sourceWidth / width));
                std::uint32_t sum[3] = {0, 0, 0};
                for (int sy = top; sy < bottom; ++sy)
                {
                    const std::uint8_t* pixel = source + (static_cast<std::size_t>(sy) * static_cast<std::size_t>(sourceWidth) + static_cast<std::size_t>(left)) * 4u;
                    for (int sx = left; sx < right; ++sx, pixel += 4)
                    {
                        sum[0] += pixel[0];
                        sum[1] += pixel[1];
                        sum[2] += pixel[2];
                    }
                }
                const std::uint32_t count = static_cast<std::uint32_t>((bottom - top) * (right - left));
                row[0] = static_cast<std::uint8_t>((sum[0] + count / 2) / count);
                row[1] = static_cast<std::uint8_t>((sum[1] + count / 2) / count);
                row[2] = static_cast<std::uint8_t>((sum[2] + count / 2) / count);
                row[3] = 255;
                row += 4;
            }
        }
    });
}

// The screens that have a texture, which is on materials or may be. On the thread that draws.
std::vector<CameraScreen*>& texturedScreens()
{
    static std::vector<CameraScreen*> screens;
    return screens;
}

} // namespace

CameraScreen::CameraScreen()
    : NodeObject(NodeObjectKind::CameraScreen)
{
}

CameraScreen::~CameraScreen()
{
    releaseGpu();
}

void CameraScreen::setCamera(std::string name)
{
    m_camera = std::move(name);
}

void CameraScreen::setSize(int width, int height)
{
    m_width = std::clamp(width, 16, 4096);
    m_height = std::clamp(height, 16, 4096);
}

void CameraScreen::setEvery(int frames)
{
    m_every = std::clamp(frames, 1, 600);
    // One that waits does not wait longer than it now would.
    m_wait = std::min(m_wait, m_every - 1);
}

bool CameraScreen::due()
{
    if (m_wait > 0)
    {
        --m_wait;
        return false;
    }
    return true;
}

Texture* CameraScreen::target(RenderSystem& renderSystem)
{
    if (m_texture && (m_renderSystem != &renderSystem || m_textureWidth != m_width || m_textureHeight != m_height))
    {
        // Another size, or another renderer: the materials take the new texture at the
        // next draw.
        releaseGpu();
    }
    if (!m_texture)
    {
        m_texture = renderSystem.createDynamicTexture(m_width, m_height);
        if (!m_texture)
        {
            return nullptr;
        }
        m_renderSystem = &renderSystem;
        m_textureWidth = m_width;
        m_textureHeight = m_height;
        texturedScreens().push_back(this);
    }
    return m_texture.get();
}

void CameraScreen::missed()
{
    // Not every frame: a renderer that fails once is likely to fail again, and each try is
    // a frame's work.
    m_wait = std::max(m_every, 30) - 1;
}

bool CameraScreen::keptFor(const Material* material, Texture*& previous) const
{
    for (const Swap& swap : m_swaps)
    {
        if (swap.material == material)
        {
            previous = swap.previous;
            return true;
        }
    }
    return false;
}

void CameraScreen::shown()
{
    // The next one is `every` frames from this one, whenever this one came.
    m_wait = m_every - 1;
    if (m_texture)
    {
        ++m_pictures;
    }
}

void CameraScreen::show(RenderSystem& renderSystem, const Image& picture)
{
    m_wait = m_every - 1;
    if (picture.empty() || picture.pixels.size() < static_cast<std::size_t>(picture.width) * static_cast<std::size_t>(picture.height) * 4u)
    {
        return;
    }
    Texture* texture = target(renderSystem);
    if (!texture)
    {
        return;
    }
    resample(picture, m_textureWidth, m_textureHeight, m_pixels);
    if (renderSystem.updateTexture(texture, m_pixels.data()))
    {
        ++m_pictures;
    }
}

void CameraScreen::prepareDraw(Node& node)
{
    Texture* texture = m_texture.get();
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
    if (texture && m_pictures > 0 && gameObject)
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
            if (it->material->albedo() == texture)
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
            // What the material had before any screen. With the picture of another screen
            // that is shown on it too (two screens on one material), that is what the other
            // one keeps: its picture is gone when that screen is. A picture of another
            // screen that the game put there is what the material had, and that screen
            // takes it out of here when it lets go of it (releaseGpu).
            Texture* before = material->albedo();
            for (const CameraScreen* other : texturedScreens())
            {
                if (other != this && before && other->m_texture.get() == before)
                {
                    other->keptFor(material, before);
                    break;
                }
            }
            // Never this screen's own picture, which another screen may have kept from a
            // material the game lent it to: it goes when this screen does.
            if (before == texture)
            {
                before = nullptr;
            }
            m_swaps.push_back({material, before});
        }
        if (material->albedo() != texture)
        {
            material->setAlbedo(texture);
        }
    }
}

void CameraScreen::restoreMaterials()
{
    for (const Swap& swap : m_swaps)
    {
        if (swap.material && swap.material->albedo() == m_texture.get())
        {
            swap.material->setAlbedo(swap.previous);
        }
    }
    m_swaps.clear();
}

void CameraScreen::releaseGpu()
{
    restoreMaterials();
    if (m_texture && m_renderSystem)
    {
        m_renderSystem->forgetTexture(m_texture.get());
    }
    if (m_texture)
    {
        std::vector<CameraScreen*>& screens = texturedScreens();
        screens.erase(std::remove(screens.begin(), screens.end(), this), screens.end());
        // A screen that keeps this picture as what a material had has nothing to give back.
        for (CameraScreen* other : screens)
        {
            for (Swap& swap : other->m_swaps)
            {
                if (swap.previous == m_texture.get())
                {
                    swap.previous = nullptr;
                }
            }
        }
    }
    m_texture.reset();
    m_renderSystem = nullptr;
    m_textureWidth = 0;
    m_textureHeight = 0;
    m_pictures = 0;
}

void CameraScreen::onDetached()
{
    releaseGpu();
}

void drawCameraScreens(
    Scene& scene, RenderSystem& renderSystem, const std::function<void()>& drawFrame, CameraScreenWait& wait)
{
    // The renderer keeps one picture at a time: a capture's comes first, then the one a
    // screen is still owed.
    if (scene.captureAwaited())
    {
        return;
    }
    // Somebody asked for the picture of the next frame: a screen's frame would be taken
    // for it. Not while one of its own is awaited, which is the same flag in a browser.
    if (!wait.screen && renderSystem.presentedCaptureArmed())
    {
        return;
    }
    if (wait.screen)
    {
        if (!scene.hasCameraScreen(wait.screen))
        {
            wait.screen = nullptr;
        }
        else
        {
            Image late;
            if (renderSystem.takePresentedCapture(late) && !late.empty())
            {
                wait.screen->show(renderSystem, late);
                wait.screen = nullptr;
            }
            else if (!renderSystem.presentedCapturePending() || ++wait.frames > 120)
            {
                // It is not coming.
                wait.screen->missed();
                wait.screen = nullptr;
            }
            else
            {
                return;
            }
        }
    }
    std::vector<CameraScreen*> due;
    scene.cameraScreensDue(due);
    for (CameraScreen* screen : due)
    {
        if (!scene.beginScreenDraw(*screen))
        {
            continue;
        }
        // Straight into the screen's texture where the renderer can; read back otherwise.
        Texture* texture = screen->target(renderSystem);
        const bool direct = texture && renderSystem.requestHiddenFrameInto(texture);
        if (!direct && !renderSystem.requestHiddenCapture())
        {
            scene.endScreenDraw();
            return;
        }
        // A whole frame from the screen's camera, with no UI over it, that is not presented.
        renderSystem.beginFrame();
        if (drawFrame)
        {
            drawFrame();
        }
        renderSystem.endFrame();
        renderSystem.present();
        scene.endScreenDraw();
        if (direct)
        {
            screen->shown();
            continue;
        }
        Image picture;
        if (renderSystem.takePresentedCapture(picture) && !picture.empty())
        {
            screen->show(renderSystem, picture);
            continue;
        }
        if (!renderSystem.presentedCapturePending())
        {
            // No picture, and none on its way: this renderer gives it at once or not at
            // all. The screen tries again later, and the others are drawn.
            screen->missed();
            continue;
        }
        // Read back later (a browser): nothing else is drawn for a screen until it comes.
        wait.screen = screen;
        wait.frames = 0;
        return;
    }
}

} // namespace mh
