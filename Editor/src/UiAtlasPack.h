#pragma once

#include "MostlyHarmless/Image.h"

#include <vector>

namespace mh::editor
{

struct PackRect
{
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
};

// Transparent RGBA8 sheet.
mh::Image makeBlankRgbaImage(int width, int height);

// Next power of two >= value (value <= 0 → 1).
int nextPowerOfTwo(int value);

// Next square atlas size after (width, height). If non-square, first try square S=max(w,h);
// if already square, next pot (doubled when already pot). Returns 0 if that would exceed maxSize.
int nextAtlasSize(int width, int height, int maxSize);

// Shelf-pack sizes into atlasW×atlasH with `padding` px between sprites (and from edges = 0).
// On success, outRects has one entry per size (pixel rects without padding).
bool shelfPack(
    int atlasW,
    int atlasH,
    int padding,
    const std::vector<PackRect>& sizes,
    std::vector<PackRect>& outRects);

// Place one w×h rect without moving occupied (padding gap between sprites).
bool shelfPackPlace(
    int atlasW,
    int atlasH,
    int padding,
    const std::vector<PackRect>& occupied,
    int w,
    int h,
    PackRect& outRect);

// Copy src RGBA into dst at (dstX, dstY). Clips to dst bounds; no scaling.
void blitImage(mh::Image& dst, int dstX, int dstY, const mh::Image& src);

// Copy a sub-rect of src into dst at (dstX, dstY).
void blitImageRect(
    mh::Image& dst,
    int dstX,
    int dstY,
    const mh::Image& src,
    int srcX,
    int srcY,
    int srcW,
    int srcH);

} // namespace mh::editor
