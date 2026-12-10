#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/Vector2.h"

#include <cstdint>
#include <functional>

namespace mh::ui
{

class Widget;

// Bounce curves are Penner's bounce. The sample stays in 0..1 and pulls back
// three times. BounceOut settles onto the end. BounceIn reverses that.
enum class Ease : std::uint8_t
{
    Linear = 0,
    EaseIn,
    EaseOut,
    EaseInOut,
    BounceIn,
    BounceOut,
    BounceInOut
};


enum class TweenProperty : std::uint8_t
{
    Alpha = 0,
    Scale,
    Position,
    Float
};

enum class TweenStyle : std::uint8_t
{
    Once = 0,
    Loop,
    PingPong
};

// Alpha / scale / position (or a float binder). Widget-owned tweens are ticked by Canvas.
// Style Once stops and reports finished. Loop and PingPong do not.
class MH_API Tween
{
public:
    float duration = 0.2f;
    Ease ease = Ease::Linear;
    TweenStyle style = TweenStyle::Once;
    std::function<void()> onFinished;

    void bindAlpha(Widget* widget, float from, float to);
    void bindScale(Widget* widget, float from, float to);
    void bindPosition(Widget* widget, float fromX, float fromY, float toX, float toY);
    void bindFloat(float* value, float from, float to);

    void play();
    void stop();
    void update(float dt);

    bool isPlaying() const { return m_playing; }
    float factor() const { return m_factor; }
    TweenProperty property() const { return m_property; }

private:
    TweenProperty m_property = TweenProperty::Alpha;
    Widget* m_widget = nullptr;
    float* m_float = nullptr;
    float m_fromA = 0.f;
    float m_toA = 1.f;
    float m_fromSX = 1.f;
    float m_toSX = 1.f;
    float m_fromX = 0.f;
    float m_fromY = 0.f;
    float m_toX = 0.f;
    float m_toY = 0.f;

    bool m_playing = false;
    bool m_reverse = false;
    float m_factor = 0.f;
    float m_elapsed = 0.f;

    void apply(float t);
    static float evaluate(Ease ease, float t);
};

} // namespace mh::ui
