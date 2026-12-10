#include "ImageCook.h"

#include "ProjectFolder.h"

#include "MostlyHarmless/ImageImporter.h"
#include "MostlyHarmless/Paths.h"

#include <cctype>
#include <system_error>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincodec.h>
#include <objbase.h>
#endif

namespace
{

std::string lowerExtension(const std::filesystem::path& path)
{
    std::string ext = mh::pathToUtf8(path.extension());
    for (char& c : ext)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return ext;
}

std::filesystem::path uniqueSibling(const std::filesystem::path& dest)
{
    const std::filesystem::path parent = dest.parent_path();
    const std::string stem = mh::pathToUtf8(dest.stem());
    const std::string ext = mh::pathToUtf8(dest.extension());
    for (int i = 2; i < 10000; ++i)
    {
        const std::filesystem::path candidate = parent / mh::pathFromUtf8(stem + "_" + std::to_string(i) + ext);
        std::error_code ec;
        if (!std::filesystem::exists(candidate, ec))
        {
            return candidate;
        }
    }
    return {};
}

std::filesystem::path safeSourceRelative(const std::filesystem::path& original, const std::filesystem::path& requested)
{
    std::filesystem::path relative = requested.empty() ? original.filename() : requested;
    if (relative.is_absolute())
    {
        relative = original.filename();
    }
    for (const auto& part : relative)
    {
        if (part == "..")
        {
            return original.filename();
        }
    }
    if (relative.empty())
    {
        return original.filename();
    }
    return relative;
}

#ifdef _WIN32

bool loadImageWic(const std::filesystem::path& path, mh::Image& out, mh::ColorSpace colorSpace, std::string& error)
{
    const HRESULT init = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const bool uninit = init == S_OK || init == S_FALSE;
    if (FAILED(init) && init != RPC_E_CHANGED_MODE)
    {
        error = "Could not start image decode";
        return false;
    }

    IWICImagingFactory* factory = nullptr;
    IWICBitmapDecoder* decoder = nullptr;
    IWICBitmapFrameDecode* frame = nullptr;
    IWICFormatConverter* converter = nullptr;
    bool ok = false;

    HRESULT hr = CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factory));
    if (SUCCEEDED(hr))
    {
        hr = factory->CreateDecoderFromFilename(
            path.wstring().c_str(),
            nullptr,
            GENERIC_READ,
            WICDecodeMetadataCacheOnDemand,
            &decoder);
    }
    if (SUCCEEDED(hr))
    {
        hr = decoder->GetFrame(0, &frame);
    }
    if (SUCCEEDED(hr))
    {
        hr = factory->CreateFormatConverter(&converter);
    }
    if (SUCCEEDED(hr))
    {
        hr = converter->Initialize(
            frame,
            GUID_WICPixelFormat32bppRGBA,
            WICBitmapDitherTypeNone,
            nullptr,
            0.0,
            WICBitmapPaletteTypeCustom);
    }
    UINT width = 0;
    UINT height = 0;
    if (SUCCEEDED(hr))
    {
        hr = converter->GetSize(&width, &height);
    }
    if (SUCCEEDED(hr) && width > 0 && height > 0)
    {
        const UINT stride = width * 4;
        const UINT bytes = stride * height;
        out.width = static_cast<int>(width);
        out.height = static_cast<int>(height);
        out.format = (colorSpace == mh::ColorSpace::sRGB) ? mh::PixelFormat::RGBA8Srgb : mh::PixelFormat::RGBA8Unorm;
        out.pixels.resize(bytes);
        hr = converter->CopyPixels(nullptr, stride, bytes, out.pixels.data());
        ok = SUCCEEDED(hr);
    }
    if (!ok)
    {
        error = "Could not decode " + mh::pathToUtf8(path.filename());
        out = {};
    }

    if (converter)
    {
        converter->Release();
    }
    if (frame)
    {
        frame->Release();
    }
    if (decoder)
    {
        decoder->Release();
    }
    if (factory)
    {
        factory->Release();
    }
    if (uninit)
    {
        CoUninitialize();
    }
    return ok;
}

#endif

} // namespace

std::string genericUtf8Path(const std::filesystem::path& path)
{
    std::string text = mh::pathToUtf8(path);
    for (char& c : text)
    {
        if (c == '\\')
        {
            c = '/';
        }
    }
    return text;
}

std::string projectRelativeUtf8(const std::filesystem::path& projectDir, const std::filesystem::path& file)
{
    std::error_code ec;
    std::filesystem::path base = std::filesystem::weakly_canonical(projectDir, ec);
    if (ec)
    {
        base = projectDir.lexically_normal();
    }
    ec.clear();
    std::filesystem::path full = std::filesystem::weakly_canonical(file, ec);
    if (ec)
    {
        full = file.lexically_normal();
    }
    const std::filesystem::path relative = full.lexically_relative(base);
    if (relative.empty() || relative.is_absolute())
    {
        return {};
    }
    for (const auto& part : relative)
    {
        if (part == "..")
        {
            return {};
        }
    }
    return genericUtf8Path(relative);
}

bool archiveProjectSource(
    const std::filesystem::path& projectDir,
    const std::filesystem::path& original,
    const std::filesystem::path& relativeUnderSource,
    std::string& relativeOut,
    std::string& error,
    bool* createdNew)
{
    relativeOut.clear();
    if (createdNew)
    {
        *createdNew = false;
    }
    std::error_code ec;
    if (original.empty() || !std::filesystem::is_regular_file(original, ec))
    {
        error = "Original file is missing";
        return false;
    }
    const std::filesystem::path under = safeSourceRelative(original, relativeUnderSource);
    std::filesystem::path dest = projectDir / kProjectSourceFolder / under;
    std::filesystem::create_directories(dest.parent_path(), ec);
    if (ec)
    {
        error = "Could not create Source";
        return false;
    }
    if (std::filesystem::exists(dest, ec))
    {
        if (std::filesystem::equivalent(dest, original, ec))
        {
            relativeOut = projectRelativeUtf8(projectDir, dest);
            return !relativeOut.empty();
        }
        dest = uniqueSibling(dest);
        if (dest.empty())
        {
            error = "Could not name the Source copy";
            return false;
        }
        std::filesystem::create_directories(dest.parent_path(), ec);
    }
    std::filesystem::copy_file(original, dest, std::filesystem::copy_options::overwrite_existing, ec);
    if (ec)
    {
        error = "Could not copy the original into Source";
        return false;
    }
    relativeOut = projectRelativeUtf8(projectDir, dest);
    if (relativeOut.empty())
    {
        std::filesystem::remove(dest, ec);
        error = "Could not record the Source path";
        return false;
    }
    if (createdNew)
    {
        *createdNew = true;
    }
    return true;
}

bool cookImageFile(
    const std::filesystem::path& source,
    const std::filesystem::path& destPng,
    mh::ColorSpace colorSpace,
    bool directXNormal,
    std::string& error)
{
    mh::Image image;
    const std::string ext = lowerExtension(source);
    if (ext == ".tif" || ext == ".tiff")
    {
#ifdef _WIN32
        if (!loadImageWic(source, image, colorSpace, error))
        {
            return false;
        }
#else
        error = "TIFF import is only available on Windows";
        return false;
#endif
    }
    else if (!mh::loadImage(source, image, colorSpace))
    {
        error = "Could not decode " + mh::pathToUtf8(source.filename());
        return false;
    }

    if (directXNormal)
    {
        image.convertDirectXNormalToOpenGL();
    }
    std::error_code ec;
    std::filesystem::create_directories(destPng.parent_path(), ec);
    if (!mh::saveImage(destPng, image))
    {
        error = "Could not write cooked PNG";
        return false;
    }
    return true;
}

const char* colorSpaceJsonId(mh::ColorSpace colorSpace)
{
    return colorSpace == mh::ColorSpace::sRGB ? "srgb" : "linear";
}

mh::ColorSpace colorSpaceFromJsonId(const std::string& id)
{
    if (id == "linear")
    {
        return mh::ColorSpace::Linear;
    }
    return mh::ColorSpace::sRGB;
}
