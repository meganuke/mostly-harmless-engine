#include "MostlyHarmless/UiSlider.h"

#include "MostlyHarmless/UiAtlas.h"

#include <algorithm>
#include <cmath>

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

} // namespace

void sliderThumbRect(
    float value,
    float width,
    float height,
    float thumbSize,
    float& x0,
    float& y0,
    float& x1,
    float& y1)
{
    float v = std::isfinite(value) ? value : 0.f;
    v = std::clamp(v, 0.f, 1.f);
    float size = thumbSize;
    if (!std::isfinite(size) || size <= 0.f)
    {
        size = height > 0.f ? height : 0.f;
    }
    const float center = v * width;
    x0 = center - size * 0.5f;
    x1 = center + size * 0.5f;
    y0 = (height - size) * 0.5f;
    y1 = y0 + size;
}

void Slider::setValue(float v, bool notify)
{
    const float clamped = std::clamp(v, 0.f, 1.f);
    if (clamped == value)
    {
        return;
    }
    value = clamped;
    markContentDirty();
    if (notify && onChanged)
    {
        onChanged(value);
    }
}

bool Slider::hitTest(float cx, float cy, bool ignoreRaycastTarget) const
{
    if (!hitGates(ignoreRaycastTarget))
    {
        return false;
    }
    float lx = 0.f;
    float ly = 0.f;
    if (!canvasToLocal(cx, cy, lx, ly))
    {
        return false;
    }
    if (lx >= 0.f && lx <= w && ly >= 0.f && ly <= h)
    {
        return true;
    }
    if (thumb.empty())
    {
        return false;
    }
    float x0 = 0.f;
    float y0 = 0.f;
    float x1 = 0.f;
    float y1 = 0.f;
    sliderThumbRect(value, w, h, thumbSize, x0, y0, x1, y1);
    if (!(x1 > x0) || !(y1 > y0))
    {
        return false;
    }
    return lx >= x0 && lx <= x1 && ly >= y0 && ly <= y1;
}

void Slider::visualRect(float& outX, float& outY, float& outW, float& outH) const
{
    Widget::visualRect(outX, outY, outW, outH);
    if (thumb.empty())
    {
        return;
    }
    float x0 = 0.f;
    float y0 = 0.f;
    float x1 = 0.f;
    float y1 = 0.f;
    sliderThumbRect(value, w, h, thumbSize, x0, y0, x1, y1);
    if (!(x1 > x0) || !(y1 > y0))
    {
        return;
    }
    float cx0 = 0.f;
    float cy0 = 0.f;
    float cx1 = 0.f;
    float cy1 = 0.f;
    float cx2 = 0.f;
    float cy2 = 0.f;
    float cx3 = 0.f;
    float cy3 = 0.f;
    localToCanvas(x0, y0, cx0, cy0);
    localToCanvas(x1, y0, cx1, cy1);
    localToCanvas(x0, y1, cx2, cy2);
    localToCanvas(x1, y1, cx3, cy3);
    const float minX = std::min(outX, std::min(std::min(cx0, cx1), std::min(cx2, cx3)));
    const float minY = std::min(outY, std::min(std::min(cy0, cy1), std::min(cy2, cy3)));
    const float maxX = std::max(outX + outW, std::max(std::max(cx0, cx1), std::max(cx2, cx3)));
    const float maxY = std::max(outY + outH, std::max(std::max(cy0, cy1), std::max(cy2, cy3)));
    outX = minX;
    outY = minY;
    outW = maxX - minX;
    outH = maxY - minY;
}

void Slider::applyFromEventX()
{
    if (w <= 0.f)
    {
        return;
    }
    // eventX is canvas space. x is local once the slider has a parent.
    const float t = (eventX - canvasX()) / w;
    setValue(t, true);
}

void Slider::onFill(Geometry& g)
{
    // Require a resolved atlas sprite - empty/missing name skips textured draw
    // (unlike SpriteWidget, which falls back to full-atlas UVs).
    const SpriteData* spr = nullptr;
    int texW = 1;
    int texH = 1;
    if (atlas)
    {
        spr = atlas->get(m_spriteName);
        texW = atlas->textureWidth();
        texH = atlas->textureHeight();
    }
    if (!spr)
    {
        return;
    }

    float u0 = 0.f;
    float v0 = 0.f;
    float u1 = 1.f;
    float v1 = 1.f;
    spriteUv(*spr, texW, texH, u0, v0, u1, v1);

    pushQuad(g, 0.f, 0.f, w, h, u0, v0, u1, v1, trackColor, alpha);
    const float fillW = w * std::clamp(value, 0.f, 1.f);
    if (fillW > 0.f)
    {
        // Fill samples the same sprite rect; width scales with value (UVs stay full sprite).
        pushQuad(g, 0.f, 0.f, fillW, h, u0, v0, u1, v1, fillColor, alpha);
    }

    if (!atlas || thumb.empty())
    {
        return;
    }
    const SpriteData* knob = atlas->get(thumb);
    if (!knob)
    {
        return;
    }
    float tx0 = 0.f;
    float ty0 = 0.f;
    float tx1 = 0.f;
    float ty1 = 0.f;
    sliderThumbRect(value, w, h, thumbSize, tx0, ty0, tx1, ty1);
    if (tx1 <= tx0 || ty1 <= ty0)
    {
        return;
    }
    float ku0 = 0.f;
    float kv0 = 0.f;
    float ku1 = 1.f;
    float kv1 = 1.f;
    spriteUv(*knob, texW, texH, ku0, kv0, ku1, kv1);
    pushQuad(g, tx0, ty0, tx1, ty1, ku0, kv0, ku1, kv1, thumbColor, alpha);
}

void Slider::onPress(bool down)
{
    if (down)
    {
        applyFromEventX();
    }
}

void Slider::onDrag(float /*dx*/, float /*dy*/)
{
    applyFromEventX();
}

} // namespace mh::ui