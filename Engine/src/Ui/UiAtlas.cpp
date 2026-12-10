#include "MostlyHarmless/UiAtlas.h"

#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/RenderSystem.h"

namespace mh::ui
{

bool Atlas::load(RenderSystem& renderSystem, Image image, std::vector<SpriteData> sprites)
{
    if (image.empty())
    {
        logError("Ui Atlas: empty image");
        return false;
    }
    m_texture = renderSystem.createTexture(image, GpuSamplerMode::ClampLinear);
    if (!m_texture)
    {
        logError("Ui Atlas: createTexture failed");
        return false;
    }
    m_sprites = std::move(sprites);
    m_byName.clear();
    for (std::size_t i = 0; i < m_sprites.size(); ++i)
    {
        m_byName[m_sprites[i].name] = i;
    }
    return true;
}

bool Atlas::load(
    RenderSystem& renderSystem,
    const std::filesystem::path& imagePath,
    const std::vector<SpriteData>& sprites)
{
    Image image;
    if (!loadImage(imagePath, image, ColorSpace::sRGB))
    {
        return false;
    }
    return load(renderSystem, std::move(image), sprites);
}

bool Atlas::load(
    RenderSystem& renderSystem,
    const std::string& imagePath,
    const std::vector<SpriteData>& sprites)
{
    return load(renderSystem, std::filesystem::path(imagePath), sprites);
}

const SpriteData* Atlas::get(const std::string& name) const
{
    const auto it = m_byName.find(name);
    if (it == m_byName.end())
    {
        return nullptr;
    }
    return &m_sprites[it->second];
}

void Atlas::reset()
{
    m_texture.reset();
    m_sprites.clear();
    m_byName.clear();
}

} // namespace mh::ui
