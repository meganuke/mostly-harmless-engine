#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiSprite.h"
#include "MostlyHarmless/Vector3.h"

#include <functional>
#include <string>

namespace mh::ui
{

// Atlas/color button. Visual states via optional sprite swap + color tint.
// Empty hover/pressed/disabled sprite names keep the cached normal sprite.
class MH_API Button : public SpriteWidget
{
public:
    vector3 normalColor{0.78f, 0.78f, 0.82f};
    vector3 hoverColor{0.95f, 0.95f, 1.f};
    vector3 pressedColor{0.55f, 0.55f, 0.65f};
    vector3 disabledColor{0.45f, 0.45f, 0.5f};
    std::string hoverSprite;
    std::string pressedSprite;
    std::string disabledSprite;
    std::function<void()> onClickFn;

    // Cache Document `sprite` after instantiate (empty state names fall back to this).
    void setNormalSprite(std::string name) { m_normalSprite = std::move(name); }
    const std::string& normalSprite() const { return m_normalSprite; }

    void syncVisual();
    void onHover(bool enter) override;
    void onPress(bool down) override;
    void onClick() override;
    bool acceptsNavigation() const override { return true; }

protected:
    void onEnabledChanged() override;

private:
    bool m_hovered = false;
    bool m_pressed = false;
    std::string m_normalSprite;
    void refreshVisual();
};

} // namespace mh::ui
