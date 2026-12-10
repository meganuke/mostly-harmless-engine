#include "MostlyHarmless/UiButton.h"

#include "MostlyHarmless/UiAtlas.h"

namespace mh::ui
{

namespace
{

// Empty names already fall back to normal. Non-empty missing atlas entries must not
// reach SpriteWidget::onFill (full-atlas UV wash); keep the cached normal sprite.
void setStateSprite(Button& b, const std::string& name)
{
    if (b.atlas && !b.atlas->get(name))
    {
        b.setSpriteName(b.normalSprite());
        return;
    }
    b.setSpriteName(name);
}

} // namespace

void Button::refreshVisual()
{
    const std::string* stateSprite = nullptr;
    vector3 col = normalColor;
    if (!enabled)
    {
        stateSprite = &disabledSprite;
        col = disabledColor;
    }
    else if (m_pressed)
    {
        stateSprite = &pressedSprite;
        col = pressedColor;
    }
    else if (m_hovered)
    {
        stateSprite = &hoverSprite;
        col = hoverColor;
    }

    const std::string& name =
        (stateSprite && !stateSprite->empty()) ? *stateSprite : m_normalSprite;
    setStateSprite(*this, name);
    setColor(col);
}

void Button::syncVisual()
{
    refreshVisual();
}

void Button::onEnabledChanged()
{
    if (!enabled)
    {
        m_hovered = false;
        m_pressed = false;
    }
    syncVisual();
}

void Button::onHover(bool enter)
{
    m_hovered = enter;
    refreshVisual();
}

void Button::onPress(bool down)
{
    m_pressed = down;
    refreshVisual();
}

void Button::onClick()
{
    if (onClickFn)
    {
        onClickFn();
    }
}

} // namespace mh::ui
