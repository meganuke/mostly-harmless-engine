#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Files.h"
#include "MostlyHarmless/TextureCodec.h"

#include "MostlyHarmless/Log.h"
#include "Platform.h"

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_PSD
#define STBI_NO_PIC
#define STBI_NO_PNM
#include "stb_image.h"

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include "stb_image_write.h"

#include <cstdio>
#include <filesystem>

namespace mh
{
namespace
{

std::filesystem::path resolveImagePath(const std::filesystem::path& path)
{
    std::error_code ec;
    if (path.is_absolute() && mh::files::exists(path))
    {
        return path;
    }

    if (mh::files::exists(path))
    {
        return std::filesystem::absolute(path);
    }

    const auto fromExe = executableDir() / path;
    if (mh::files::exists(fromExe))
    {
        return fromExe;
    }

    return path;
}

class StbImageImporter final : public ImageImporter
{
public:
    bool load(const std::filesystem::path& path, Image& out, ColorSpace colorSpace) const override
    {
        const auto resolved = resolveImagePath(path);

        int width = 0;
        int height = 0;
        int components = 0;
        // Through mh::files: the image may be a loose file or an entry of the game's pack.
        std::vector<std::uint8_t> bytes;
        stbi_uc* data = nullptr;
        if (mh::files::read(resolved, bytes) && !bytes.empty())
        {
            data = stbi_load_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &components,
                                         Image::bytesPerPixel());
        }
        if (!data)
        {
            logError("Failed to import image '%s': %s", pathToUtf8(resolved).c_str(), stbi_failure_reason());
            return false;
        }

        out.width = width;
        out.height = height;
        out.format = (colorSpace == ColorSpace::sRGB) ? PixelFormat::RGBA8Srgb : PixelFormat::RGBA8Unorm;
        out.pixels.assign(data, data + static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * Image::bytesPerPixel());
        stbi_image_free(data);

        logInfo("Loaded image %s (%dx%d)", pathToUtf8(resolved).c_str(), width, height);
        return true;
    }
};

} // namespace

const ImageImporter& stbImageImporter()
{
    static const StbImageImporter importer;
    return importer;
}

bool loadImage(const std::filesystem::path& path, Image& out, ColorSpace colorSpace)
{
    // A project whose textures were compressed keeps only the compressed copy of each one
    // (the original is in its Source folder). Whoever still wants pixels gets them from that
    // copy: the editor, a sprite that shares the file, a renderer that cannot sample BC7.
    std::error_code ec;
    if (!mh::files::exists(path) && loadImageFromCompressedCopy(path, out, colorSpace))
    {
        logInfo("Loaded image %s from its compressed copy (%dx%d)", pathToUtf8(path).c_str(), out.width, out.height);
        return true;
    }
    return stbImageImporter().load(path, out, colorSpace);
}

bool imageSize(const std::filesystem::path& path, int& width, int& height)
{
    width = 0;
    height = 0;
    const auto resolved = resolveImagePath(path);
    int components = 0;
    std::vector<std::uint8_t> bytes;
    // Most formats say it in their first bytes; a file that does not is read whole.
    if (mh::files::readStart(resolved, 64u * 1024u, bytes) && !bytes.empty() &&
        stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &components) != 0)
    {
        return true;
    }
    return mh::files::read(resolved, bytes) && !bytes.empty() &&
           stbi_info_from_memory(bytes.data(), static_cast<int>(bytes.size()), &width, &height, &components) != 0;
}

void writePngBytes(void* context, void* data, int size)
{
    if (context && data && size > 0)
    {
        std::fwrite(data, 1, static_cast<std::size_t>(size), static_cast<FILE*>(context));
    }
}

bool saveImage(const std::filesystem::path& path, const Image& image)
{
    if (image.empty())
    {
        return false;
    }
#ifdef _WIN32
    FILE* file = _wfopen(path.wstring().c_str(), L"wb");
#else
    FILE* file = std::fopen(path.string().c_str(), "wb");
#endif
    if (!file)
    {
        logError("Failed to write image '%s'", pathToUtf8(path).c_str());
        return false;
    }
    const int ok = stbi_write_png_to_func(
        writePngBytes,
        file,
        image.width,
        image.height,
        Image::bytesPerPixel(),
        image.pixels.data(),
        image.width * Image::bytesPerPixel());
    std::fclose(file);
    if (!ok)
    {
        logError("Failed to write image '%s'", pathToUtf8(path).c_str());
        return false;
    }
    return true;
}

} // namespace mh
