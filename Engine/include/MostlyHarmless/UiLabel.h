#pragma once

#include "MostlyHarmless/Api.h"
#include "MostlyHarmless/UiFont.h"
#include "MostlyHarmless/UiWidget.h"
#include "MostlyHarmless/Vector2.h"
#include "MostlyHarmless/Vector3.h"

#include <cstdint>
#include <string>

namespace mh::ui
{

class Font;

enum class LabelAlign
{
    Left,
    Center,
    Right
};

enum class LabelEffect
{
    None,
    Shadow,
    Outline
};

// BMFont or FreeType-backed label. FreeType text is shaped with HarfBuzz.
// Glyph quads use the same Geometry path as sprites;
// batchTexture() is the font page (Widget::texture). Default raycastTarget=false.
// Optional wrap when maxWidth > 0 (word break on spaces / hard newlines).
// A wrap does not shape across words. The caret index stays a UTF-8 byte index.
// With textKey set, text is that key's string in the current language (Localization.h) and
// follows a language switch on the next frame.
class MH_API Label : public Widget
{
public:
    std::string text;
    // Empty: text is what setText gave. Use setTextKey to change it.
    std::string textKey;
    float fontSize = 28.f;
    LabelAlign align = LabelAlign::Left;
    LabelEffect effect = LabelEffect::None;
    vector3 effectColor{0.f, 0.f, 0.f};
    float effectDistance = 1.f;
    // 0 = single-line (no wrap). >0 wraps to this width in local units.
    float maxWidth = 0.f;

    Label() { raycastTarget = false; }

    void setFont(Font* font);
    Font* font() const { return m_font; }

    // Fixed text. Clears textKey.
    void setText(std::string value);
    // text becomes key's string in the current language, now and after each language switch.
    // fallback shows when no language has the key; empty shows the key. An empty key stops
    // following the language and keeps the text shown.
    void setTextKey(std::string key, std::string fallback = {});
    void setFontSize(float size);
    void setAlign(LabelAlign a);
    void setEffect(LabelEffect e);
    void setEffectColor(const vector3& c);
    void setEffectDistance(float d);
    void setMaxWidth(float width);

    void prepareGeometryUpdate() override;
    void onFill(Geometry& g) override;

private:
    void refreshLocalizedText();

    Font* m_font = nullptr;
    std::uint32_t m_seenAtlasSerial = 0;
    std::string m_keyFallback;
    std::uint32_t m_seenLocaleSerial = 0;
};

// Decode one UTF-8 sequence at byte i. Writes codepoint; returns bytes consumed (>=1).
MH_API int decodeUtf8(const std::string& text, std::size_t i, int& codepoint);

// Shared advance math for Label fill + TextInput caret / click-to-index (UTF-8 aware).
MH_API float measureTextWidth(const Font& font, const std::string& text, float fontSize);
// Printed AABB for wrap layout (max line width x lineHeight * lines). maxWidth 0 = no wrap.
MH_API vector2 measureTextSize(const Font& font, const std::string& text, float fontSize, float maxWidth = 0.f);
// Local X of caret before the glyph starting at caretIndex (byte index 0..text.size).
MH_API float caretXAtIndex(
    const Font& font,
    const std::string& text,
    float fontSize,
    LabelAlign align,
    float widgetW,
    int caretIndex);
// Nearest caret byte index for local click X (widget space, origin bottom-left of widget).
MH_API int caretIndexAtX(
    const Font& font,
    const std::string& text,
    float fontSize,
    LabelAlign align,
    float widgetW,
    float localX);

} // namespace mh::ui

