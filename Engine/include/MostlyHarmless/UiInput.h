#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/UiWidget.h"

#include <cstdint>
#include <functional>
#include <string>

namespace mh
{
class Input;
}

namespace mh::ui
{

class Font;

// Single-line editable field (document type "input"). Class is TextInput to avoid clashing with mh::Input.
class MH_API TextInput : public Widget
{
public:
    std::string value;
    std::string placeholder;
    // With it set, placeholder is that key's string in the current language (Localization.h).
    std::string placeholderKey;
    float fontSize = 28.f;
    LabelAlign align = LabelAlign::Left;
    // 0 = unlimited
    int characterLimit = 0;
    std::function<void()> onSubmitFn;

    TextInput();

    void setFont(Font* font);
    Font* font() const { return m_font; }

    void setValue(std::string v);
    // Fixed placeholder. Clears placeholderKey.
    void setPlaceholder(std::string p);
    // placeholder becomes key's string in the current language, as Label::setTextKey.
    void setPlaceholderKey(std::string key, std::string fallback = {});
    void setFontSize(float size);
    void setAlign(LabelAlign a);
    void setCharacterLimit(int limit);

    bool acceptsFocus() const override { return true; }
    bool wantsTextInput() const override { return m_focused; }

    void onFocusChanged(bool focused) override;
    void onPress(bool down) override;
    void onClick() override;
    void prepareGeometryUpdate() override;
    void onFill(Geometry& g) override;

    // Called by Canvas::processText while this widget is focused.
    void processText(mh::Input& input, float dt);

private:
    Font* m_font = nullptr;
    Label m_label;
    std::uint32_t m_seenAtlasSerial = 0;
    int m_caret = 0;
    bool m_focused = false;
    bool m_selectAll = false;
    float m_blink = 0.f;
    bool m_caretVisible = true;

    void syncLabelDisplay();
    void insertUtf8(const std::string& utf8);
    void backspace();
    void deleteForward();
    void moveCaret(int delta);
    void clampCaret();
    void appendCaret(Geometry& g) const;
    void placeCaretFromEventX();
    void refreshLocalizedPlaceholder();

    std::string m_placeholderFallback;
    std::uint32_t m_seenLocaleSerial = 0;
};

} // namespace mh::ui
