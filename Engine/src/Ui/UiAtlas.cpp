#include "MostlyHarmless/UiAtlas.h"

#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "MostlyHarmless/RenderSystem.h"
#include "MostlyHarmless/TextureCodec.h"

namespace mh::ui
{

namespace
{

// The copy stands for the image when it was made from that file, or the file is gone.
bool sheetCopyReady(const std::filesystem::path& image)
{
    std::uint64_t recorded = 0;
    std::uint32_t hash = 0;
    if (!compressedImageSource(compressedTexturePath(image, ColorSpace::sRGB), recorded, hash))
    {
        return false;
    }
    if (!mh::files::exists(image))
    {
        return true;
    }
    std::uint64_t actual = 0;
    return mh::files::size(image, actual) && actual == recorded;
}

} // namespace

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
    m_width = image.width;
    m_height = image.height;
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
    // Where the project asks (graphics.compressedUiSheets), a sheet with a compressed copy
    // that was made from it is that copy: a quarter of the memory.
    CompressedImage copy;
    if (uiSheetCompression() && renderSystem.supportsCompressedTextures() && sheetCopyReady(imagePath) &&
        loadCompressedImage(compressedTexturePath(imagePath, ColorSpace::sRGB), copy))
    {
        // The sprites are measured in the image's pixels, and the copy may be smaller than
        // the image: the size the copy records, or the image's own, or with neither the copy's.
        int width = copy.sourceWidth;
        int height = copy.sourceHeight;
        if ((width <= 0 || height <= 0) && !(mh::files::exists(imagePath) && imageSize(imagePath, width, height)))
        {
            width = copy.width;
            height = copy.height;
        }
        // The UI samples a sheet with no smaller levels: they would mix one sprite with the next.
        copy.levels.resize(1);
        copy.data.resize(copy.levels.front().offset + copy.levels.front().size);
        m_texture = renderSystem.createCompressedTextureWith(copy, GpuSamplerMode::ClampLinear);
        if (m_texture)
        {
            m_width = width;
            m_height = height;
            logInfo(
                "Loaded compressed UI sheet %s (%dx%d, for an image of %dx%d)", pathToUtf8(imagePath).c_str(), copy.width, copy.height,
                width, height);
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
    m_width = 0;
    m_height = 0;
    m_sprites.clear();
    m_byName.clear();
}

} // namespace mh::ui
