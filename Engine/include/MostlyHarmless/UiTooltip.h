#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/UiSprite.h"
#include "MostlyHarmless/UiTween.h"

#include <memory>
#include <string>

namespace mh::ui
{

class Atlas;
class Font;
class Panel;

// Canvas-owned tooltip: Label (+ optional Sprite bg) + Once alpha/scale Tween.
// Follows pointer and clamps on-screen. raycastTarget=false; high depth.
// Prefer canvases without SoftClip --- clipped panels still scissor tip verts.
class MH_API Tooltip
{
public:
    float appearDuration = 0.15f;
    bool scalingTransitions = true;
    float paddingX = 10.f;
    float paddingY = 8.f;
    float maxTextWidth = 320.f;
    int depth = 10000;
    float cursorOffsetX = 14.f;
    float cursorOffsetY = -12.f;
    float fontSize = 22.f;

    Tooltip() = default;
    ~Tooltip();

    Tooltip(const Tooltip&) = delete;
    Tooltip& operator=(const Tooltip&) = delete;
    Tooltip(Tooltip&&) noexcept;
    Tooltip& operator=(Tooltip&&) noexcept;

    // Attach (or re-attach) label/bg to panel. Font required for Show. Bg optional.
    void ensure(Panel& panel, Font* font, Atlas* bgAtlas = nullptr, const std::string& bgSprite = {});
    // After Canvas/Panel move: widgets already live on panel; only retarget raw Panel*.
    void retargetPanel(Panel& panel);

    void setFont(Font* font);
    Font* font() const;

    void show(const std::string& text);
    void hide();
    // Snap invisible (no fade). Used by Canvas::cancelPointer / pause open.
    void hideImmediate();
    bool isVisible() const { return m_target > 0.5f; }

    void setPointer(float canvasX, float canvasY);
    void update(float dt, float canvasW, float canvasH);

    Label* label() { return m_label.get(); }
    SpriteWidget* background() { return m_bg.get(); }

private:
    void detach();
    void layout(float canvasW, float canvasH);

    std::unique_ptr<Label> m_label;
    std::unique_ptr<SpriteWidget> m_bg;
    Panel* m_panel = nullptr;
    bool m_hasBg = false;
    float m_pointerX = 0.f;
    float m_pointerY = 0.f;
    float m_target = 0.f;
    Tween m_tweenAlpha;
    Tween m_tweenScale;
};

} // namespace mh::ui
