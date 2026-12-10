#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Vector3.h"

#include <functional>
#include <string>

namespace mh::ui
{

// Horizontal 0-1 slider. The bar is the hit target, and a named thumb adds the
// knob rect, including the half that hangs past each end. Track and fill sample
// the atlas sprite (m_spriteName) via shared spriteUv, tinted by trackColor/fillColor.
// Empty/missing sprite skips textured draw. Drag updates value from pointer X
// (Widget::eventX) along the bar width. Use as a ProgressBar with raycastTarget=false
// and setValue from code.
class MH_API Slider : public Widget
{
public:
    float value = 0.f; // clamped 0–1
    vector3 trackColor{0.25f, 0.25f, 0.3f};
    vector3 fillColor{0.4f, 0.7f, 0.95f};
    // Empty thumb draws nothing. thumbSize <= 0 uses the bar height as a square knob.
    std::string thumb;
    float thumbSize = 0.f;
    vector3 thumbColor{1.f, 1.f, 1.f};
    std::function<void(float)> onChanged;

    void setValue(float v, bool notify = true);
    void onFill(Geometry& g) override;
    bool hitTest(float cx, float cy, bool ignoreRaycastTarget = false) const override;
    void visualRect(float& outX, float& outY, float& outW, float& outH) const override;
    void onPress(bool down) override;
    void onDrag(float dx, float dy) override;
    // Selected by navigation, left and right move the value by this much.
    bool acceptsNavigation() const override { return true; }
    static constexpr float kNavigationStep = 0.1f;

private:
    void applyFromEventX();
};

// Knob rect in widget space. The center sits on value * width, so the ends hang
// half a knob past the bar. Slider::hitTest includes that rect. thumbSize <= 0 uses height.
MH_API void sliderThumbRect(
    float value,
    float width,
    float height,
    float thumbSize,
    float& x0,
    float& y0,
    float& x1,
    float& y1);

} // namespace mh::ui
