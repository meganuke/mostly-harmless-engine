#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Image.h"

#include <filesystem>

namespace mh
{

class MH_API ImageImporter
{
public:
    virtual ~ImageImporter() = default;
    virtual bool load(const std::filesystem::path& path, Image& out, ColorSpace colorSpace) const = 0;
};

MH_API const ImageImporter& stbImageImporter();
MH_API bool loadImage(const std::filesystem::path& path, Image& out, ColorSpace colorSpace);
MH_API bool saveImage(const std::filesystem::path& path, const Image& image);
// The size of an image in pixels, from the start of its file: nothing is decoded. False for
// a file that is not there or is no image.
MH_API bool imageSize(const std::filesystem::path& path, int& width, int& height);

} // namespace mh
