#include "MostlyHarmless/UiAtlas.h"

#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/TextureCodec.h"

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
    nameSprites(std::move(sprites));
    return true;
}

void Atlas::nameSprites(std::vector<SpriteData> sprites)
{
    m_sprites = std::move(sprites);
    m_byName.clear();
    for (std::size_t i = 0; i < m_sprites.size(); ++i)
    {
        m_byName[m_sprites[i].name] = i;
    }
}

bool Atlas::load(
    RenderSystem& renderSystem,
    const std::filesystem::path& imagePath,
    const std::vector<SpriteData>& sprites)
{
    // A sheet with a compressed copy that is up to date takes a quarter of the memory.
    CompressedImage copy;
    if (renderSystem.supportsCompressedTextures() && compressedCopyReady(imagePath, ColorSpace::sRGB) &&
        loadCompressedImage(compressedTexturePath(imagePath, ColorSpace::sRGB), copy))
    {
        // The UI samples a sheet with no smaller levels: they would mix one sprite with the next.
        copy.levels.resize(1);
        copy.data.resize(copy.levels.front().offset + copy.levels.front().size);
        m_texture = renderSystem.createCompressedTextureWith(copy, GpuSamplerMode::ClampLinear);
        if (m_texture)
        {
            logInfo("Loaded compressed UI sheet %s (%dx%d)", pathToUtf8(imagePath).c_str(), copy.width, copy.height);
            nameSprites(sprites);
            return true;
        }
    }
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
