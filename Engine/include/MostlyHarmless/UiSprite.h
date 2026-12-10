#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Vector2.h"

#include <string>

namespace mh::ui
{

class MH_API SpriteWidget : public Widget
{
public:
    enum class Type
    {
        Simple,
        Sliced,
        Tiled,
        Filled
    };

    // Horizontal and vertical trim one edge. Radial90/180/360 sweep from the
    // bottom (or bottom-left) the way Unity's Image fill does. fillInvert
    // reverses that sweep. Advanced sliced fill is not this.
    enum class FillDirection
    {
        Horizontal,
        Vertical,
        Radial90,
        Radial180,
        Radial360
    };

    // Mirrors the sprite UVs. Geometry stays put. None is the default and is omitted from JSON.
    enum class Flip
    {
        None,
        Horizontal,
        Vertical,
        Both
    };

    Type type = Type::Simple;
    // Used when type == Filled. Amount < epsilon emits no verts.
    float fillAmount = 1.f;
    FillDirection fillDirection = FillDirection::Horizontal;
    bool fillInvert = false;
    Flip flip = Flip::None;

    void setType(Type t);
    void setFillAmount(float amount);
    void setFillDirection(FillDirection dir);
    void setFillInvert(bool invert);
    void setFlip(Flip f);

    void setSprite(std::string name);
    const std::string& sprite() const { return m_spriteName; }

    void onFill(Geometry& g) override;
};

// One filled quad. Corners are bottom-left, bottom-right, top-right, top-left.
struct MH_API FillQuad
{
    vector2 xy[4];
    vector2 uv[4];
};

// Writes 0..4 quads. Horizontal and vertical write one. Radial360 writes up to four.
MH_API int buildFilledQuads(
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
    int capacity);

inline void applySpriteFlip(SpriteWidget::Flip flip, float& u0, float& v0, float& u1, float& v1)
{
    if (flip == SpriteWidget::Flip::Horizontal || flip == SpriteWidget::Flip::Both)
    {
        const float swap = u0;
        u0 = u1;
        u1 = swap;
    }
    if (flip == SpriteWidget::Flip::Vertical || flip == SpriteWidget::Flip::Both)
    {
        const float swap = v0;
        v0 = v1;
        v1 = swap;
    }
}

} // namespace mh::ui
