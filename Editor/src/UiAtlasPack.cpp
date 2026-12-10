#include "UiAtlasPack.h"

#include <algorithm>
#include <cstdint>

namespace mh::editor
{

mh::Image makeBlankRgbaImage(int width, int height)
{
    mh::Image image;
    if (width <= 0 || height <= 0)
    {
        return image;
    }
    image.width = width;
    image.height = height;
    image.format = mh::PixelFormat::RGBA8Srgb;
    image.pixels.assign(
        static_cast<std::size_t>(width) * static_cast<std::size_t>(height) *
            static_cast<std::size_t>(mh::Image::bytesPerPixel()),
        0);
    return image;
}

int nextPowerOfTwo(int value)
{
    if (value <= 1)
    {
        return 1;
    }
    unsigned v = static_cast<unsigned>(value - 1);
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return static_cast<int>(v + 1);
}

int nextAtlasSize(int width, int height, int maxSize)
{
    if (width <= 0 || height <= 0)
    {
        return 0;
    }
    const int m = std::max(width, height);
    // Non-square: first try square S = max(w,h) before doubling.
    if (width != height)
    {
        if (m > maxSize)
        {
            return 0;
        }
        return m;
    }
    // Square: next pot of side, doubled if already pot.
    int n = nextPowerOfTwo(m);
    if (n <= m)
    {
        if (n > maxSize / 2)
        {
            return 0;
        }
        n *= 2;
    }
    if (n > maxSize)
    {
        return 0;
    }
    return n;
}

bool shelfPack(
    int atlasW,
    int atlasH,
    int padding,
    const std::vector<PackRect>& sizes,
    std::vector<PackRect>& outRects)
{
    outRects.clear();
    if (atlasW <= 0 || atlasH <= 0)
    {
        return false;
    }
    const int pad = std::max(0, padding);
    int x = 0;
    int y = 0;
    int shelfH = 0;
    outRects.reserve(sizes.size());
    for (const PackRect& size : sizes)
    {
        if (size.w <= 0 || size.h <= 0)
        {
            return false;
        }
        if (size.w > atlasW || size.h > atlasH)
        {
            return false;
        }
        if (x > 0 && x + size.w > atlasW)
        {
            x = 0;
            y += shelfH + pad;
            shelfH = 0;
        }
        if (y + size.h > atlasH)
        {
            return false;
        }
        PackRect placed;
        placed.x = x;
        placed.y = y;
        placed.w = size.w;
        placed.h = size.h;
        outRects.push_back(placed);
        x += size.w + pad;
        shelfH = std::max(shelfH, size.h);
    }
    return true;
}

static bool overlapsWithPadding(const PackRect& a, const PackRect& b, int padding)
{
    const int pad = std::max(0, padding);
    return a.x < b.x + b.w + pad && a.x + a.w + pad > b.x && a.y < b.y + b.h + pad &&
           a.y + a.h + pad > b.y;
}

bool shelfPackPlace(
    int atlasW,
    int atlasH,
    int padding,
    const std::vector<PackRect>& occupied,
    int w,
    int h,
    PackRect& outRect)
{
    if (atlasW <= 0 || atlasH <= 0 || w <= 0 || h <= 0 || w > atlasW || h > atlasH)
    {
        return false;
    }
    const int pad = std::max(0, padding);
    std::vector<int> xs;
    std::vector<int> ys;
    xs.push_back(0);
    ys.push_back(0);
    for (const PackRect& o : occupied)
    {
        xs.push_back(o.x);
        xs.push_back(o.x + o.w + pad);
        ys.push_back(o.y);
        ys.push_back(o.y + o.h + pad);
    }
    std::sort(xs.begin(), xs.end());
    xs.erase(std::unique(xs.begin(), xs.end()), xs.end());
    std::sort(ys.begin(), ys.end());
    ys.erase(std::unique(ys.begin(), ys.end()), ys.end());

    for (int y : ys)
    {
        if (y < 0 || y + h > atlasH)
        {
            continue;
        }
        for (int x : xs)
        {
            if (x < 0 || x + w > atlasW)
            {
                continue;
            }
            PackRect cand;
            cand.x = x;
            cand.y = y;
            cand.w = w;
            cand.h = h;
            bool hit = false;
            for (const PackRect& o : occupied)
            {
                if (o.w <= 0 || o.h <= 0)
                {
                    continue;
                }
                if (overlapsWithPadding(cand, o, pad))
                {
                    hit = true;
                    break;
                }
            }
            if (!hit)
            {
                outRect = cand;
                return true;
            }
        }
    }
    return false;
}

void blitImage(mh::Image& dst, int dstX, int dstY, const mh::Image& src)
{
    blitImageRect(dst, dstX, dstY, src, 0, 0, src.width, src.height);
}

void blitImageRect(
    mh::Image& dst,
    int dstX,
    int dstY,
    const mh::Image& src,
    int srcX,
    int srcY,
    int srcW,
    int srcH)
{
    if (dst.empty() || src.empty() || srcW <= 0 || srcH <= 0)
    {
        return;
    }
    const int bpp = mh::Image::bytesPerPixel();
    for (int row = 0; row < srcH; ++row)
    {
        const int sy = srcY + row;
        const int dy = dstY + row;
        if (sy < 0 || sy >= src.height || dy < 0 || dy >= dst.height)
        {
            continue;
        }
        for (int col = 0; col < srcW; ++col)
        {
            const int sx = srcX + col;
            const int dx = dstX + col;
            if (sx < 0 || sx >= src.width || dx < 0 || dx >= dst.width)
            {
                continue;
            }
            const std::size_t si =
                (static_cast<std::size_t>(sy) * static_cast<std::size_t>(src.width) +
                 static_cast<std::size_t>(sx)) *
                static_cast<std::size_t>(bpp);
            const std::size_t di =
                (static_cast<std::size_t>(dy) * static_cast<std::size_t>(dst.width) +
                 static_cast<std::size_t>(dx)) *
                static_cast<std::size_t>(bpp);
            dst.pixels[di + 0] = src.pixels[si + 0];
            dst.pixels[di + 1] = src.pixels[si + 1];
            dst.pixels[di + 2] = src.pixels[si + 2];
            dst.pixels[di + 3] = src.pixels[si + 3];
        }
    }
}

} // namespace mh::editor
