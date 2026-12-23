#include "MostlyHarmless/UiTween.h"

#include "MostlyHarmless/UiCanvas.h"
#include "MostlyHarmless/UiPanel.h"
#include "MostlyHarmless/UiWidget.h"

#include <algorithm>
#include <cmath>

namespace
{

// Penner easeOutBounce. Three pullbacks, result in 0..1.
float bounceOut(float t)
{
    constexpr float kN = 7.5625f;
    constexpr float kD = 2.75f;
    if (t < 1.f / kD)
    {
        return kN * t * t;
    }
    if (t < 2.f / kD)
    {
        t -= 1.5f / kD;
        return kN * t * t + 0.75f;
    }
    if (t < 2.5f / kD)
    {
        t -= 2.25f / kD;
        return kN * t * t + 0.9375f;
    }
    t -= 2.625f / kD;
    return kN * t * t + 0.984375f;
}

} // namespace

namespace mh::ui
{

float Tween::evaluate(Ease ease, float t)
{
    t = std::clamp(t, 0.f, 1.f);
    switch (ease)
    {
    case Ease::EaseIn:
        return t * t;
    case Ease::EaseOut:
        return 1.f - (1.f - t) * (1.f - t);
    case Ease::EaseInOut:
        return (t < 0.5f) ? (2.f * t * t) : (1.f - std::pow(-2.f * t + 2.f, 2.f) * 0.5f);
    case Ease::BounceIn:
        return 1.f - bounceOut(1.f - t);
    case Ease::BounceOut:
        return bounceOut(t);
    case Ease::BounceInOut:
        return (t < 0.5f) ? (1.f - bounceOut(1.f - 2.f * t)) * 0.5f
                          : (1.f + bounceOut(2.f * t - 1.f)) * 0.5f;
    case Ease::Linear:
    default:
        return t;
    }
}

void Tween::bindAlpha(Widget* widget, float from, float to)
{
    m_property = TweenProperty::Alpha;
    m_widget = widget;
    m_float = nullptr;
    m_fromA = from;
    m_toA = to;
}

void Tween::bindScale(Widget* widget, float from, float to)
{
    m_property = TweenProperty::Scale;
    m_widget = widget;
    m_float = nullptr;
    m_fromSX = from;
    m_toSX = to;
}

void Tween::bindPosition(Widget* widget, float fromX, float fromY, float toX, float toY)
{
    m_property = TweenProperty::Position;
    m_widget = widget;
    m_float = nullptr;
    m_fromX = fromX;
    m_fromY = fromY;
    m_toX = toX;
    m_toY = toY;
}

void Tween::bindFloat(float* value, float from, float to)
{
    m_property = TweenProperty::Float;
    m_widget = nullptr;
    m_float = value;
    m_fromA = from;
    m_toA = to;
}

void Tween::play()
{
    m_playing = true;
    m_reverse = false;
    m_elapsed = 0.f;
    m_factor = 0.f;
    apply(0.f);
}

void Tween::stop()
{
    m_playing = false;
}

void Tween::apply(float t)
{
    const float k = evaluate(ease, t);
    switch (m_property)
    {
    case TweenProperty::Alpha:
        if (m_widget)
        {
            m_widget->setAlpha(m_fromA + (m_toA - m_fromA) * k);
        }
        break;
    case TweenProperty::Scale:
        if (m_widget)
        {
            m_widget->setScale(m_fromSX + (m_toSX - m_fromSX) * k);
        }
        break;
    case TweenProperty::Position:
        if (m_widget)
        {
            m_widget->setPosition(
                m_fromX + (m_toX - m_fromX) * k,
                m_fromY + (m_toY - m_fromY) * k);
            if (m_widget->anchor != Anchor::None)
            {
                // Against what the anchor is applied to: the parent for a child, the canvas
                // for a root (Canvas::applyAnchors).
                if (const Widget* parent = m_widget->parent())
                {
                    m_widget->deriveAnchorOffsets(parent->w, parent->h);
                }
                else if (Panel* panel = m_widget->panel())
                {
                    if (Canvas* canvas = panel->canvas())
                    {
                        m_widget->deriveAnchorOffsets(canvas->canvasWidth(), canvas->canvasHeight());
                    }
                }
            }
            if (Panel* panel = m_widget->panel())
            {
                for (Widget* other : panel->widgets())
                {
                    if (other)
                    {
                        other->noteContentPose(m_widget);
                    }
                }
            }
        }
        break;
    case TweenProperty::Float:
        if (m_float)
        {
            *m_float = m_fromA + (m_toA - m_fromA) * k;
        }
        break;
    }
}

void Tween::update(float dt)
{
    if (!m_playing)
    {
        return;
    }
    const float dur = std::max(0.0001f, duration);
    float remain = m_elapsed + std::max(0.f, dt);
    int legs = 0;
    while (remain >= dur && legs < 32)
    {
        remain -= dur;
        ++legs;
        if (style == TweenStyle::PingPong)
        {
            m_reverse = !m_reverse;
            continue;
        }
        if (style == TweenStyle::Loop)
        {
            continue;
        }
        m_elapsed = dur;
        m_factor = 1.f;
        apply(1.f);
        m_playing = false;
        if (onFinished)
        {
            onFinished();
        }
        return;
    }
    m_elapsed = remain;
    m_factor = remain / dur;
    apply(m_reverse ? (1.f - m_factor) : m_factor);
}

} // namespace mh::ui
