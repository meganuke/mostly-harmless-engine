#include "MostlyHarmless/UiTooltip.h"

#include "MostlyHarmless/UiPanel.h"

#include <algorithm>
#include <cmath>

namespace mh::ui
{

Tooltip::~Tooltip()
{
    detach();
}

Tooltip::Tooltip(Tooltip&& other) noexcept
    : appearDuration(other.appearDuration)
    , scalingTransitions(other.scalingTransitions)
    , paddingX(other.paddingX)
    , paddingY(other.paddingY)
    , maxTextWidth(other.maxTextWidth)
    , depth(other.depth)
    , cursorOffsetX(other.cursorOffsetX)
    , cursorOffsetY(other.cursorOffsetY)
    , fontSize(other.fontSize)
    , m_label(std::move(other.m_label))
    , m_bg(std::move(other.m_bg))
    , m_panel(other.m_panel)
    , m_hasBg(other.m_hasBg)
    , m_pointerX(other.m_pointerX)
    , m_pointerY(other.m_pointerY)
    , m_target(other.m_target)
{
    other.m_panel = nullptr;
    other.m_target = 0.f;
    other.m_hasBg = false;
}

Tooltip& Tooltip::operator=(Tooltip&& other) noexcept
{
    if (this != &other)
    {
        detach();
        appearDuration = other.appearDuration;
        scalingTransitions = other.scalingTransitions;
        paddingX = other.paddingX;
        paddingY = other.paddingY;
        maxTextWidth = other.maxTextWidth;
        depth = other.depth;
        cursorOffsetX = other.cursorOffsetX;
        cursorOffsetY = other.cursorOffsetY;
        fontSize = other.fontSize;
        m_label = std::move(other.m_label);
        m_bg = std::move(other.m_bg);
        m_panel = other.m_panel;
        m_hasBg = other.m_hasBg;
        m_pointerX = other.m_pointerX;
        m_pointerY = other.m_pointerY;
        m_target = other.m_target;
        other.m_panel = nullptr;
        other.m_target = 0.f;
        other.m_hasBg = false;
    }
    return *this;
}

void Tooltip::detach()
{
    m_tweenAlpha.stop();
    m_tweenScale.stop();
    if (m_panel)
    {
        if (m_label)
        {
            m_panel->remove(m_label.get());
        }
        if (m_bg)
        {
            m_panel->remove(m_bg.get());
        }
    }
    m_panel = nullptr;
}

void Tooltip::ensure(Panel& panel, Font* font, Atlas* bgAtlas, const std::string& bgSprite)
{
    if (m_panel && m_panel != &panel)
    {
        detach();
    }
    m_panel = &panel;

    if (!m_label)
    {
        m_label = std::make_unique<Label>();
        m_label->raycastTarget = false;
        m_label->visible = false;
        m_label->align = LabelAlign::Left;
    }
    m_label->setDepth(depth + 1);
    m_label->setFont(font);
    m_label->setFontSize(fontSize);
    m_label->setMaxWidth(maxTextWidth);

    m_hasBg = (bgAtlas != nullptr) && !bgSprite.empty();
    if (m_hasBg)
    {
        if (!m_bg)
        {
            m_bg = std::make_unique<SpriteWidget>();
            m_bg->raycastTarget = false;
            m_bg->visible = false;
            // Sliced: a rounded sprite keeps its corners however big the text makes the box.
            m_bg->setType(SpriteWidget::Type::Sliced);
        }
        m_bg->setDepth(depth);
        m_bg->setAtlas(bgAtlas);
        m_bg->setSprite(bgSprite);
        m_bg->setColor({0.08f, 0.08f, 0.1f});
        m_panel->add(m_bg.get());
    }
    else if (m_bg)
    {
        m_panel->remove(m_bg.get());
        m_bg.reset();
    }

    m_panel->add(m_label.get());
}


void Tooltip::retargetPanel(Panel& panel)
{
    m_panel = &panel;
}

void Tooltip::hideImmediate()
{
    m_target = 0.f;
    m_tweenAlpha.stop();
    m_tweenScale.stop();
    m_tweenAlpha.onFinished = nullptr;
    m_tweenScale.onFinished = nullptr;
    if (m_label)
    {
        m_label->visible = false;
        m_label->setAlpha(0.f);
        m_label->setScale(1.f);
        m_label->setText(std::string{});
    }
    if (m_bg)
    {
        m_bg->visible = false;
        m_bg->setAlpha(0.f);
        m_bg->setScale(1.f);
    }
}

void Tooltip::setFont(Font* font)
{
    if (m_label)
    {
        m_label->setFont(font);
    }
}

Font* Tooltip::font() const
{
    return m_label ? m_label->font() : nullptr;
}

void Tooltip::show(const std::string& text)
{
    if (!m_label || !m_label->font() || text.empty())
    {
        hide();
        return;
    }

    m_target = 1.f;
    m_label->setText(text);
    m_label->setFontSize(fontSize);
    m_label->setMaxWidth(maxTextWidth);
    m_label->visible = true;
    if (m_bg)
    {
        m_bg->visible = m_hasBg;
    }

    const float fromA = m_label->alpha;
    const float startA = fromA < 0.01f ? 0.f : fromA;
    const float startS = scalingTransitions ? (fromA < 0.01f ? 1.35f : m_label->scale) : 1.f;

    m_tweenAlpha.duration = appearDuration;
    m_tweenAlpha.ease = Ease::EaseOut;
    m_tweenAlpha.onFinished = nullptr;
    m_tweenAlpha.bindAlpha(m_label.get(), startA, 1.f);
    m_tweenAlpha.play();

    if (scalingTransitions)
    {
        m_tweenScale.duration = appearDuration;
        m_tweenScale.ease = Ease::EaseOut;
        m_tweenScale.onFinished = nullptr;
        m_tweenScale.bindScale(m_label.get(), startS, 1.f);
        m_tweenScale.play();
        if (m_bg)
        {
            m_bg->setScale(startS);
        }
    }
    else
    {
        m_tweenScale.stop();
        m_label->setScale(1.f);
        if (m_bg)
        {
            m_bg->setScale(1.f);
        }
    }
}

void Tooltip::hide()
{
    if (!m_label)
    {
        m_target = 0.f;
        return;
    }
    if (m_target < 0.5f && m_label->alpha <= 0.01f)
    {
        m_label->visible = false;
        if (m_bg)
        {
            m_bg->visible = false;
        }
        return;
    }

    m_target = 0.f;
    const float fromA = m_label->alpha;
    const float fromS = m_label->scale;

    m_tweenAlpha.duration = appearDuration;
    m_tweenAlpha.ease = Ease::EaseIn;
    m_tweenAlpha.onFinished = [this]() {
        if (m_label)
        {
            m_label->visible = false;
            m_label->setText(std::string{});
        }
        if (m_bg)
        {
            m_bg->visible = false;
        }
    };
    m_tweenAlpha.bindAlpha(m_label.get(), fromA, 0.f);
    m_tweenAlpha.play();

    if (scalingTransitions)
    {
        m_tweenScale.duration = appearDuration;
        m_tweenScale.ease = Ease::EaseIn;
        m_tweenScale.onFinished = nullptr;
        m_tweenScale.bindScale(m_label.get(), fromS, 1.2f);
        m_tweenScale.play();
    }
    else
    {
        m_tweenScale.stop();
    }
}

void Tooltip::setPointer(float canvasX, float canvasY)
{
    m_pointerX = canvasX;
    m_pointerY = canvasY;
}

void Tooltip::layout(float canvasW, float canvasH)
{
    if (!m_label || !m_label->font() || m_label->text.empty())
    {
        return;
    }

    const vector2 textSize =
        measureTextSize(*m_label->font(), m_label->text, m_label->fontSize, m_label->maxWidth);
    const float textW = std::max(1.f, textSize.x);
    const float textH = std::max(1.f, textSize.y);
    m_label->setSize(textW, textH);

    float boxW = textW;
    float boxH = textH;
    if (m_hasBg && m_bg)
    {
        boxW = textW + paddingX * 2.f;
        boxH = textH + paddingY * 2.f;
        m_bg->setSize(boxW, boxH);
    }

    float x = m_pointerX + cursorOffsetX;
    float y = m_pointerY + cursorOffsetY - boxH;
    x = std::clamp(x, 0.f, std::max(0.f, canvasW - boxW));
    y = std::clamp(y, 0.f, std::max(0.f, canvasH - boxH));

    if (m_hasBg && m_bg)
    {
        m_bg->setPosition(x, y);
        m_label->setPosition(x + paddingX, y + paddingY);
        m_bg->setAlpha(m_label->alpha * 0.92f);
        m_bg->setScale(m_label->scale);
    }
    else
    {
        m_label->setPosition(x, y);
    }
}

void Tooltip::update(float dt, float canvasW, float canvasH)
{
    if (!m_label)
    {
        return;
    }
    m_tweenAlpha.update(dt);
    m_tweenScale.update(dt);
    if (m_bg && m_label->visible)
    {
        m_bg->setAlpha(m_label->alpha * 0.92f);
        m_bg->setScale(m_label->scale);
    }
    if (m_label->visible)
    {
        layout(canvasW, canvasH);
    }
}

} // namespace mh::ui
