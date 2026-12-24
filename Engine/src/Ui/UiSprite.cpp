#include "MostlyHarmless/UiSprite.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/UiAtlas.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace mh::ui
{
namespace
{

void pushQuad(
    Geometry& g,
    float x0,
    float y0,
    float x1,
    float y1,
    float u0,
    float v0,
    float u1,
    float v1,
    const vector3& color,
    float alpha)
{
    const std::uint32_t base = static_cast<std::uint32_t>(g.verts.size());
    (void)base;
    g.verts.push_back({x0, y0, 0.f});
    g.verts.push_back({x1, y0, 0.f});
    g.verts.push_back({x1, y1, 0.f});
    g.verts.push_back({x0, y1, 0.f});
    g.uvs.push_back({u0, v0});
    g.uvs.push_back({u1, v0});
    g.uvs.push_back({u1, v1});
    g.uvs.push_back({u0, v1});
    for (int i = 0; i < 4; ++i)
    {
        g.cols.push_back(color);
        g.alphas.push_back(alpha);
    }
}

// Keep under Panel kMaxUiVerts (~65000) / 4. Pathological tile density soft-fails (no verts).
constexpr std::uint32_t kMaxTiledQuads = 16000;
constexpr float kFillEpsilon = 0.001f;

} // namespace

void SpriteWidget::setType(Type t)
{
    if (type == t)
    {
        return;
    }
    type = t;
    markContentDirty();
}

void SpriteWidget::setFillAmount(float amount)
{
    // std::clamp leaves NaN unchanged; treat non-finite as 0 so verts stay finite.
    float a = std::isfinite(amount) ? amount : 0.f;
    a = std::clamp(a, 0.f, 1.f);
    if (fillAmount == a)
    {
        return;
    }
    fillAmount = a;
    markContentDirty();
}

void SpriteWidget::setFillDirection(FillDirection dir)
{
    if (fillDirection == dir)
    {
        return;
    }
    fillDirection = dir;
    markContentDirty();
}

void SpriteWidget::setFillInvert(bool invert)
{
    if (fillInvert == invert)
    {
        return;
    }
    fillInvert = invert;
    markContentDirty();
}

void SpriteWidget::setFlip(Flip f)
{
    if (flip == f)
    {
        return;
    }
    flip = f;
    markContentDirty();
}

void SpriteWidget::setSprite(std::string name)
{
    setSpriteName(std::move(name));
}

namespace
{

struct Corner2
{
    float x = 0.f;
    float y = 0.f;
};

float lerp(float a, float b, float t)
{
    return a + (b - a) * t;
}

// Cuts a quad by an angle about one of its corners. `clockwise` is the way the sweep turns.
// Corners are 0 bottom-left, 1 top-left, 2 top-right, 3 bottom-right.
void radialCut(Corner2* xy, float cosAngle, float sinAngle, bool clockwise, int corner)
{
    const int i0 = corner;
    const int i1 = (corner + 1) % 4;
    const int i2 = (corner + 2) % 4;
    const int i3 = (corner + 3) % 4;
    float cos = cosAngle;
    float sin = sinAngle;

    if ((corner & 1) == 1)
    {
        if (sin > cos)
        {
            cos /= sin;
            sin = 1.f;
            if (clockwise)
            {
                xy[i1].x = lerp(xy[i0].x, xy[i2].x, cos);
                xy[i2].x = xy[i1].x;
            }
        }
        else if (cos > sin)
        {
            sin /= cos;
            cos = 1.f;
            if (!clockwise)
            {
                xy[i2].y = lerp(xy[i0].y, xy[i2].y, sin);
                xy[i3].y = xy[i2].y;
            }
        }
        else
        {
            cos = 1.f;
            sin = 1.f;
        }
        if (!clockwise)
        {
            xy[i3].x = lerp(xy[i0].x, xy[i2].x, cos);
        }
        else
        {
            xy[i1].y = lerp(xy[i0].y, xy[i2].y, sin);
        }
    }
    else
    {
        if (cos > sin)
        {
            sin /= cos;
            cos = 1.f;
            if (!clockwise)
            {
                xy[i1].y = lerp(xy[i0].y, xy[i2].y, sin);
                xy[i2].y = xy[i1].y;
            }
        }
        else if (sin > cos)
        {
            cos /= sin;
            sin = 1.f;
            if (clockwise)
            {
                xy[i2].x = lerp(xy[i0].x, xy[i2].x, cos);
                xy[i3].x = xy[i2].x;
            }
        }
        else
        {
            cos = 1.f;
            sin = 1.f;
        }
        if (clockwise)
        {
            xy[i3].y = lerp(xy[i0].y, xy[i2].y, sin);
        }
        else
        {
            xy[i1].x = lerp(xy[i0].x, xy[i2].x, cos);
        }
    }
}

bool radialCutQuad(Corner2* xy, Corner2* uv, float fill, bool clockwise, int corner)
{
    if (fill < 0.001f)
    {
        return false;
    }
    if ((corner & 1) == 1)
    {
        clockwise = !clockwise;
    }
    if (!clockwise && fill > 0.999f)
    {
        return true;
    }
    float angle = std::clamp(fill, 0.f, 1.f);
    if (clockwise)
    {
        angle = 1.f - angle;
    }
    angle *= 90.f * 3.14159265f / 180.f;
    radialCut(xy, std::cos(angle), std::sin(angle), clockwise, corner);
    radialCut(uv, std::cos(angle), std::sin(angle), clockwise, corner);
    return true;
}

void setRect(Corner2* xy, Corner2* uv, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1)
{
    xy[0] = {x0, y0};
    xy[1] = {x0, y1};
    xy[2] = {x1, y1};
    xy[3] = {x1, y0};
    uv[0] = {u0, v0};
    uv[1] = {u0, v1};
    uv[2] = {u1, v1};
    uv[3] = {u1, v0};
}

void emitQuad(FillQuad& quad, const Corner2* xy, const Corner2* uv)
{
    // Panel winding is bottom-left, bottom-right, top-right, top-left.
    const int order[4] = {0, 3, 2, 1};
    for (int i = 0; i < 4; ++i)
    {
        quad.xy[i] = {xy[order[i]].x, xy[order[i]].y};
        quad.uv[i] = {uv[order[i]].x, uv[order[i]].y};
    }
}

void emitRadialSlice(
    FillQuad* out,
    int& count,
    int capacity,
    float x0,
    float y0,
    float x1,
    float y1,
    float u0,
    float v0,
    float u1,
    float v1,
    float fx0,
    float fy0,
    float fx1,
    float fy1,
    float fill,
    bool clockwise,
    int corner)
{
    if (count >= capacity)
    {
        return;
    }
    Corner2 xy[4];
    Corner2 uv[4];
    xy[0].x = lerp(x0, x1, fx0);
    xy[1].x = xy[0].x;
    xy[2].x = lerp(x0, x1, fx1);
    xy[3].x = xy[2].x;
    xy[0].y = lerp(y0, y1, fy0);
    xy[1].y = lerp(y0, y1, fy1);
    xy[2].y = xy[1].y;
    xy[3].y = xy[0].y;
    uv[0].x = lerp(u0, u1, fx0);
    uv[1].x = uv[0].x;
    uv[2].x = lerp(u0, u1, fx1);
    uv[3].x = uv[2].x;
    uv[0].y = lerp(v0, v1, fy0);
    uv[1].y = lerp(v0, v1, fy1);
    uv[2].y = uv[1].y;
    uv[3].y = uv[0].y;
    if (!radialCutQuad(xy, uv, std::clamp(fill, 0.f, 1.f), clockwise, corner))
    {
        return;
    }
    emitQuad(out[count], xy, uv);
    ++count;
}

} // namespace

int buildFilledQuads(
    SpriteWidget::FillDirection direction,
    float amount,
    bool invert,
    float x0,
    float y0,
    float x1,
    float y1,
    float u0,
    float v0,
    float u1,
    float v1,
    FillQuad* out,
    int capacity)
{
    if (!out || capacity <= 0)
    {
        return 0;
    }
    float amt = std::isfinite(amount) ? amount : 0.f;
    amt = std::clamp(amt, 0.f, 1.f);
    if (amt < 0.001f)
    {
        return 0;
    }

    if (direction == SpriteWidget::FillDirection::Horizontal ||
        direction == SpriteWidget::FillDirection::Vertical)
    {
        float fx0 = x0;
        float fy0 = y0;
        float fx1 = x1;
        float fy1 = y1;
        float fu0 = u0;
        float fv0 = v0;
        float fu1 = u1;
        float fv1 = v1;
        if (direction == SpriteWidget::FillDirection::Horizontal)
        {
            const float span = (x1 - x0) * amt;
            const float uspan = (u1 - u0) * amt;
            if (invert)
            {
                fx0 = x1 - span;
                fu0 = u1 - uspan;
            }
            else
            {
                fx1 = x0 + span;
                fu1 = u0 + uspan;
            }
        }
        else
        {
            const float span = (y1 - y0) * amt;
            const float vspan = (v1 - v0) * amt;
            if (invert)
            {
                fy0 = y1 - span;
                fv0 = v1 - vspan;
            }
            else
            {
                fy1 = y0 + span;
                fv1 = v0 + vspan;
            }
        }
        if (fx1 <= fx0 || fy1 <= fy0)
        {
            return 0;
        }
        Corner2 xy[4];
        Corner2 uv[4];
        setRect(xy, uv, fx0, fy0, fx1, fy1, fu0, fv0, fu1, fv1);
        emitQuad(out[0], xy, uv);
        return 1;
    }

    // The default sweep is clockwise. fillInvert reverses it.
    const bool clockwise = !invert;
    int count = 0;
    if (direction == SpriteWidget::FillDirection::Radial90)
    {
        Corner2 xy[4];
        Corner2 uv[4];
        setRect(xy, uv, x0, y0, x1, y1, u0, v0, u1, v1);
        if (radialCutQuad(xy, uv, amt, clockwise, 0))
        {
            emitQuad(out[0], xy, uv);
            count = 1;
        }
        return count;
    }

    if (direction == SpriteWidget::FillDirection::Radial180)
    {
        for (int side = 0; side < 2; ++side)
        {
            const float val = clockwise ? amt * 2.f - static_cast<float>(side)
                                        : amt * 2.f - static_cast<float>(1 - side);
            // Origin bottom: left half first, then right half.
            const float fx0 = side == 0 ? 0.f : 0.5f;
            const float fx1 = side == 0 ? 0.5f : 1.f;
            emitRadialSlice(
                out, count, capacity, x0, y0, x1, y1, u0, v0, u1, v1, fx0, 0.f, fx1, 1.f, val, clockwise,
                (side + 3) % 4);
        }
        return count;
    }

    for (int corner = 0; corner < 4; ++corner)
    {
        const float fx0 = corner < 2 ? 0.f : 0.5f;
        const float fx1 = corner < 2 ? 0.5f : 1.f;
        const float fy0 = (corner == 0 || corner == 3) ? 0.f : 0.5f;
        const float fy1 = (corner == 0 || corner == 3) ? 0.5f : 1.f;
        const float val = clockwise ? amt * 4.f - static_cast<float>(corner)
                                    : amt * 4.f - static_cast<float>(3 - corner);
        emitRadialSlice(
            out, count, capacity, x0, y0, x1, y1, u0, v0, u1, v1, fx0, fy0, fx1, fy1, val, clockwise,
            (corner + 2) % 4);
    }
    return count;
}

void SpriteWidget::onFill(Geometry& g)
{
    float u0 = 0.f;
    float v0 = 0.f;
    float u1 = 1.f;
    float v1 = 1.f;
    const SpriteData* spr = nullptr;
    int texW = 1;
    int texH = 1;
    if (atlas)
    {
        spr = atlas->get(m_spriteName);
        texW = atlas->textureWidth();
        texH = atlas->textureHeight();
    }
    if (spr)
    {
        spriteUv(*spr, texW, texH, u0, v0, u1, v1);
    }
    applySpriteFlip(flip, u0, v0, u1, v1);

    // Simple keeps full-atlas UV fallback when sprite is missing/empty.
    if (type == Type::Simple)
    {
        pushQuad(g, 0.f, 0.f, w, h, u0, v0, u1, v1, color, alpha);
        return;
    }

    // Tiled / Filled / Sliced: no empty-sprite wash (would inherit full-atlas UVs).
    if (!spr)
    {
        return;
    }

    if (type == Type::Filled)
    {
        FillQuad quads[4];
        const int count = buildFilledQuads(
            fillDirection, fillAmount, fillInvert, 0.f, 0.f, w, h, u0, v0, u1, v1, quads, 4);
        for (int i = 0; i < count; ++i)
        {
            const FillQuad& quad = quads[i];
            for (int c = 0; c < 4; ++c)
            {
                g.verts.push_back({quad.xy[c].x, quad.xy[c].y, 0.f});
                g.uvs.push_back(quad.uv[c]);
                g.cols.push_back(color);
                g.alphas.push_back(alpha);
            }
        }
        return;
    }

    if (type == Type::Tiled)
    {
        // Borders shrink the tile motif (inner UV only). No 9-slice chrome.
        const float bl = static_cast<float>(spr->borderL);
        const float br = static_cast<float>(spr->borderR);
        const float bt = static_cast<float>(spr->borderT);
        const float bb = static_cast<float>(spr->borderB);
        const float sw = static_cast<float>(std::max(1, spr->w));
        const float sh = static_cast<float>(std::max(1, spr->h));

        const float tileW = sw - bl - br;
        const float tileH = sh - bb - bt;
        if (tileW < 2.f || tileH < 2.f)
        {
            return;
        }

        const float iu0 = u0 + (bl / sw) * (u1 - u0);
        const float iu1 = u1 - (br / sw) * (u1 - u0);
        const float iv0 = v0 + (bb / sh) * (v1 - v0);
        const float iv1 = v1 - (bt / sh) * (v1 - v0);

        const float colsF = std::ceil(w / tileW);
        const float rowsF = std::ceil(h / tileH);
        if (colsF > 0.f && rowsF > 0.f
            && colsF * rowsF > static_cast<float>(kMaxTiledQuads))
        {
            // Soft fail: one widget cannot exceed Panel vert budget safely.
            logError(
                "Ui Sprite: tiled soft-fail (%.0fx%.0f tiles exceeds %u max)",
                colsF,
                rowsF,
                kMaxTiledQuads);
            return;
        }

        for (float ty = 0.f; ty < h;)
        {
            float y1 = ty + tileH;
            float tv1 = iv1;
            if (y1 > h)
            {
                y1 = h;
                const float frac = (y1 - ty) / tileH;
                tv1 = iv0 + frac * (iv1 - iv0);
            }
            for (float tx = 0.f; tx < w;)
            {
                float x1 = tx + tileW;
                float tu1 = iu1;
                if (x1 > w)
                {
                    x1 = w;
                    const float frac = (x1 - tx) / tileW;
                    tu1 = iu0 + frac * (iu1 - iu0);
                }
                pushQuad(g, tx, ty, x1, y1, iu0, iv0, tu1, tv1, color, alpha);
                tx += tileW;
            }
            ty += tileH;
        }
        return;
    }

    // Sliced: 3x3 from borders. Borders are in atlas pixels; scale to widget size.
    const float bl = static_cast<float>(spr->borderL);
    const float br = static_cast<float>(spr->borderR);
    const float bt = static_cast<float>(spr->borderT);
    const float bb = static_cast<float>(spr->borderB);
    const float sw = static_cast<float>(std::max(1, spr->w));
    const float sh = static_cast<float>(std::max(1, spr->h));

    const float x0 = 0.f;
    const float x1 = std::min(bl, w * 0.5f);
    const float x2 = std::max(w - std::min(br, w * 0.5f), x1);
    const float x3 = w;
    const float y0 = 0.f;
    const float y1 = std::min(bb, h * 0.5f);
    const float y2 = std::max(h - std::min(bt, h * 0.5f), y1);
    const float y3 = h;

    const float su0 = u0;
    const float su1 = u0 + (bl / sw) * (u1 - u0);
    const float su2 = u1 - (br / sw) * (u1 - u0);
    const float su3 = u1;
    const float sv0 = v0;
    const float sv1 = v0 + (bb / sh) * (v1 - v0);
    const float sv2 = v1 - (bt / sh) * (v1 - v0);
    const float sv3 = v1;

    const float xs[4] = {x0, x1, x2, x3};
    const float ys[4] = {y0, y1, y2, y3};
    const float us[4] = {su0, su1, su2, su3};
    const float vs[4] = {sv0, sv1, sv2, sv3};
    for (int row = 0; row < 3; ++row)
    {
        for (int col = 0; col < 3; ++col)
        {
            if (xs[col + 1] <= xs[col] || ys[row + 1] <= ys[row])
            {
                continue;
            }
            pushQuad(
                g,
                xs[col],
                ys[row],
                xs[col + 1],
                ys[row + 1],
                us[col],
                vs[row],
                us[col + 1],
                vs[row + 1],
                color,
                alpha);
        }
    }
}

} // namespace mh::ui
