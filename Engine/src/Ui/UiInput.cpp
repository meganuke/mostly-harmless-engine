#include "MostlyHarmless/UiInput.h"
#include "MostlyHarmless/Localization.h"

#include "MostlyHarmless/Input.h"
#include "MostlyHarmless/Texture.h"
#include "MostlyHarmless/UiFont.h"

#include <algorithm>
#include <cstdint>

namespace mh::ui
{
namespace
{

void pushQuad(
    Geometry& g,
    float x0,
    float y0,
    float x1,
    float y1,
    float u0,
    float v0,
    float u1,
    float v1,
    const vector3& color,
    float alpha)
{
    g.verts.push_back({x0, y0, 0.f});
    g.verts.push_back({x1, y0, 0.f});
    g.verts.push_back({x1, y1, 0.f});
    g.verts.push_back({x0, y1, 0.f});
    g.uvs.push_back({u0, v0});
    g.uvs.push_back({u1, v0});
    g.uvs.push_back({u1, v1});
    g.uvs.push_back({u0, v1});
    for (int i = 0; i < 4; ++i)
    {
        g.cols.push_back(color);
        g.alphas.push_back(alpha);
    }
}

int utf8Bytes(const std::string& s, std::size_t i)
{
    if (i >= s.size())
    {
        return 0;
    }
    const unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80)
    {
        return 1;
    }
    if ((c & 0xE0) == 0xC0 && i + 1 < s.size())
    {
        return 2;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < s.size())
    {
        return 3;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < s.size())
    {
        return 4;
    }
    return 1;
}

bool caretSolidUv(const Font& font, float& u, float& v)
{
    Texture* tex = font.texture();
    if (!tex)
    {
        return false;
    }
    const int texW = font.pageWidth() > 0 ? font.pageWidth() : tex->width();
    const int texH = font.pageHeight() > 0 ? font.pageHeight() : tex->height();
    if (texW <= 0 || texH <= 0)
    {
        return false;
    }
    const int candidates[] = {'|', '.', 'A', 'a', 'x', '#', '*'};
    const Glyph* g = nullptr;
    for (int cp : candidates)
    {
        g = font.get(cp);
        if (g && g->w > 0 && g->h > 0)
        {
            break;
        }
        g = nullptr;
    }
    if (!g)
    {
        return false;
    }
    u = (static_cast<float>(g->x) + static_cast<float>(g->w) * 0.5f) / static_cast<float>(texW);
    const float vTop = static_cast<float>(g->y) / static_cast<float>(texH);
    const float vBot = static_cast<float>(g->y + g->h) / static_cast<float>(texH);
    v = (vTop + vBot) * 0.5f;
    return true;
}

} // namespace

TextInput::TextInput()
{
    raycastTarget = true;
    m_label.raycastTarget = false;
}

void TextInput::setFont(Font* font)
{
    if (m_font == font)
    {
        return;
    }
    m_font = font;
    m_seenAtlasSerial = font ? font->atlasSerial() : 0;
    m_label.setFont(font);
    setTexture(font ? font->texture() : nullptr);
    markContentDirty();
}

void TextInput::setValue(std::string v)
{
    if (characterLimit > 0 && static_cast<int>(v.size()) > characterLimit)
    {
        v.resize(static_cast<std::size_t>(characterLimit));
    }
    if (value == v)
    {
        return;
    }
    value = std::move(v);
    clampCaret();
    markContentDirty();
}

void TextInput::setPlaceholder(std::string p)
{
    placeholderKey.clear();
    m_placeholderFallback.clear();
    if (placeholder == p)
    {
        return;
    }
    placeholder = std::move(p);
    markContentDirty();
}

void TextInput::setPlaceholderKey(std::string key, std::string fallback)
{
    placeholderKey = std::move(key);
    m_placeholderFallback = std::move(fallback);
    if (placeholderKey.empty())
    {
        m_placeholderFallback.clear();
        return;
    }
    refreshLocalizedPlaceholder();
}

void TextInput::refreshLocalizedPlaceholder()
{
    m_seenLocaleSerial = localization().serial();
    std::string text = localization().text(placeholderKey, m_placeholderFallback);
    if (placeholder != text)
    {
        placeholder = std::move(text);
        markContentDirty();
    }
}

void TextInput::setFontSize(float size)
{
    const float clamped = std::max(1.f, size);
    if (fontSize == clamped)
    {
        return;
    }
    fontSize = clamped;
    markContentDirty();
}

void TextInput::setAlign(LabelAlign a)
{
    if (align == a)
    {
        return;
    }
    align = a;
    markContentDirty();
}

void TextInput::setCharacterLimit(int limit)
{
    characterLimit = std::max(0, limit);
    if (characterLimit > 0 && static_cast<int>(value.size()) > characterLimit)
    {
        value.resize(static_cast<std::size_t>(characterLimit));
        clampCaret();
    }
    markContentDirty();
}

void TextInput::onFocusChanged(bool focused)
{
    m_focused = focused;
    m_blink = 0.f;
    m_caretVisible = true;
    if (focused)
    {
        m_caret = static_cast<int>(value.size());
        m_selectAll = true;
    }
    else
    {
        m_selectAll = false;
    }
    markContentDirty();
}

void TextInput::onPress(bool down)
{
    if (down && m_focused)
    {
        placeCaretFromEventX();
    }
}

void TextInput::onClick()
{
    if (m_focused)
    {
        placeCaretFromEventX();
    }
}

void TextInput::placeCaretFromEventX()
{
    if (!m_font)
    {
        return;
    }
    const float localX = eventX - canvasX();
    m_caret = caretIndexAtX(*m_font, value, fontSize, align, w, localX);
    m_selectAll = false;
    m_blink = 0.f;
    m_caretVisible = true;
    markContentDirty();
}

void TextInput::clampCaret()
{
    m_caret = std::max(0, std::min(m_caret, static_cast<int>(value.size())));
}

void TextInput::insertUtf8(const std::string& utf8)
{
    if (utf8.empty())
    {
        return;
    }
    if (m_selectAll)
    {
        value.clear();
        m_caret = 0;
        m_selectAll = false;
    }
    std::size_t i = 0;
    while (i < utf8.size())
    {
        const int n = utf8Bytes(utf8, i);
        if (n <= 0)
        {
            break;
        }
        if (n == 1)
        {
            const unsigned char c = static_cast<unsigned char>(utf8[i]);
            if (c < 32 || c == 127)
            {
                i += static_cast<std::size_t>(n);
                continue;
            }
        }
        if (characterLimit > 0 && static_cast<int>(value.size()) + n > characterLimit)
        {
            break;
        }
        value.insert(static_cast<std::size_t>(m_caret), utf8, i, static_cast<std::size_t>(n));
        m_caret += n;
        i += static_cast<std::size_t>(n);
    }
    markContentDirty();
}

void TextInput::backspace()
{
    if (m_selectAll)
    {
        value.clear();
        m_caret = 0;
        m_selectAll = false;
        markContentDirty();
        return;
    }
    if (m_caret <= 0 || value.empty())
    {
        return;
    }
    int i = m_caret;
    do
    {
        --i;
    } while (i > 0 && (static_cast<unsigned char>(value[static_cast<std::size_t>(i)]) & 0xC0) == 0x80);
    const int n = m_caret - i;
    value.erase(static_cast<std::size_t>(i), static_cast<std::size_t>(n));
    m_caret = i;
    markContentDirty();
}

void TextInput::deleteForward()
{
    if (m_selectAll)
    {
        value.clear();
        m_caret = 0;
        m_selectAll = false;
        markContentDirty();
        return;
    }
    if (m_caret >= static_cast<int>(value.size()))
    {
        return;
    }
    const int n = utf8Bytes(value, static_cast<std::size_t>(m_caret));
    value.erase(static_cast<std::size_t>(m_caret), static_cast<std::size_t>(n));
    markContentDirty();
}

void TextInput::moveCaret(int delta)
{
    if (m_selectAll)
    {
        m_selectAll = false;
        m_caret = (delta < 0) ? 0 : static_cast<int>(value.size());
        markContentDirty();
        return;
    }
    if (delta < 0)
    {
        if (m_caret <= 0)
        {
            return;
        }
        int i = m_caret;
        do
        {
            --i;
        } while (i > 0 && (static_cast<unsigned char>(value[static_cast<std::size_t>(i)]) & 0xC0) == 0x80);
        m_caret = i;
    }
    else if (delta > 0)
    {
        if (m_caret >= static_cast<int>(value.size()))
        {
            return;
        }
        m_caret += utf8Bytes(value, static_cast<std::size_t>(m_caret));
    }
    markContentDirty();
}

void TextInput::processText(mh::Input& input, float dt)
{
    if (!m_focused)
    {
        return;
    }

    m_blink += dt;
    if (m_blink >= 0.5f)
    {
        m_blink -= 0.5f;
        m_caretVisible = !m_caretVisible;
        markContentDirty();
    }

    std::string typed;
    if (input.drainText(typed) && !typed.empty())
    {
        insertUtf8(typed);
        m_blink = 0.f;
        m_caretVisible = true;
    }

    if (input.wasPressed(Key::Backspace))
    {
        backspace();
        m_blink = 0.f;
        m_caretVisible = true;
    }
    if (input.wasPressed(Key::Delete))
    {
        deleteForward();
        m_blink = 0.f;
        m_caretVisible = true;
    }
    if (input.wasPressed(Key::Left))
    {
        moveCaret(-1);
        m_blink = 0.f;
        m_caretVisible = true;
    }
    if (input.wasPressed(Key::Right))
    {
        moveCaret(1);
        m_blink = 0.f;
        m_caretVisible = true;
    }
    if (input.wasPressed(Key::Return))
    {
        if (onSubmitFn)
        {
            onSubmitFn();
        }
    }
}

void TextInput::syncLabelDisplay()
{
    m_label.x = 0.f;
    m_label.y = 0.f;
    m_label.w = w;
    m_label.h = h;
    m_label.color = color;
    m_label.alpha = alpha;
    m_label.setFontSize(fontSize);
    m_label.setAlign(align);
    if (m_font && m_label.font() != m_font)
    {
        m_label.setFont(m_font);
    }

    if (!m_focused && value.empty() && !placeholder.empty())
    {
        m_label.setText(placeholder);
        m_label.color = {color.x * 0.55f, color.y * 0.55f, color.z * 0.55f};
        m_label.alpha = alpha * 0.7f;
    }
    else
    {
        m_label.setText(value);
    }
}

void TextInput::prepareGeometryUpdate()
{
    if (!placeholderKey.empty() && localization().serial() != m_seenLocaleSerial)
    {
        refreshLocalizedPlaceholder();
    }
    if (!m_font)
    {
        return;
    }
    const std::uint32_t serial = m_font->atlasSerial();
    if (serial != m_seenAtlasSerial)
    {
        m_seenAtlasSerial = serial;
        markContentDirty();
    }
}

void TextInput::appendCaret(Geometry& g) const
{
    if (!m_font || !m_font->texture() || !m_caretVisible)
    {
        return;
    }
    float u = 0.f;
    float v = 0.f;
    if (!caretSolidUv(*m_font, u, v))
    {
        return;
    }

    const float caretX = caretXAtIndex(*m_font, value, fontSize, align, w, m_caret);
    const int charSize = std::max(1, m_font->charSize());
    const float scale = fontSize / static_cast<float>(charSize);
    const float lineH = static_cast<float>(m_font->lineHeight()) * scale;
    const float y0 = std::max(0.f, (h - lineH) * 0.5f);
    const float y1 = y0 + lineH;
    const float thickness = std::max(1.f, scale);
    pushQuad(g, caretX, y0, caretX + thickness, y1, u, v, u, v, color, alpha);
}

void TextInput::onFill(Geometry& g)
{
    syncLabelDisplay();
    m_label.onFill(g);
    if (m_font)
    {
        m_seenAtlasSerial = m_font->atlasSerial();
    }
    if (m_focused)
    {
        appendCaret(g);
    }
}

} // namespace mh::ui
