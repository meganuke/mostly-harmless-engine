#include "MostlyHarmless/UiLabel.h"
#include "MostlyHarmless/Localization.h"
#include "MostlyHarmless/Vector2.h"

#include "MostlyHarmless/UiFont.h"

#include <algorithm>
#include <vector>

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
    float a)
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
        g.alphas.push_back(a);
    }
}

void glyphUv(const Glyph& g, int texW, int texH, float& u0, float& v0, float& u1, float& v1)
{
    const float tw = static_cast<float>(std::max(1, texW));
    const float th = static_cast<float>(std::max(1, texH));
    u0 = static_cast<float>(g.x) / tw;
    u1 = static_cast<float>(g.x + g.w) / tw;
    v1 = static_cast<float>(g.y) / th;
    v0 = static_cast<float>(g.y + g.h) / th;
}

float alignPenX(LabelAlign align, float boxW, float textW)
{
    if (align == LabelAlign::Center)
    {
        return (boxW - textW) * 0.5f;
    }
    if (align == LabelAlign::Right)
    {
        return boxW - textW;
    }
    return 0.f;
}

struct GlyphRun
{
    const Glyph* glyph = nullptr;
    float advance = 0.f;
    float xOffset = 0.f;
    float yOffset = 0.f;
    int cluster = 0;
    int codepoint = 0;
    bool lineBreak = false;
};

struct TextLine
{
    std::vector<GlyphRun> runs;
    float width = 0.f;
};

// Shape each word on its own so a line wrap never sits inside one HarfBuzz buffer.
// Newlines and CR stay unshaped. Advances are already multiplied by scale.
void appendToken(
    const Font& font,
    const std::string& text,
    std::size_t begin,
    std::size_t end,
    float scale,
    std::vector<GlyphRun>& out)
{
    if (end <= begin)
    {
        return;
    }
    std::vector<ShapedGlyph> shaped;
    font.shape(text.substr(begin, end - begin), shaped);
    for (const ShapedGlyph& sg : shaped)
    {
        if (sg.codepoint == '\n' || sg.codepoint == '\r')
        {
            continue;
        }
        GlyphRun run;
        run.glyph = font.getGlyph(sg.glyphId);
        run.advance = sg.xAdvance * scale;
        run.xOffset = sg.xOffset;
        run.yOffset = sg.yOffset;
        run.cluster = sg.cluster + static_cast<int>(begin);
        run.codepoint = sg.codepoint;
        out.push_back(run);
    }
}

void placeStream(const Font& font, const std::string& text, float scale, std::vector<GlyphRun>& out)
{
    out.clear();
    std::size_t i = 0;
    while (i < text.size())
    {
        const char c = text[i];
        if (c == '\n' || c == '\r')
        {
            GlyphRun run;
            run.lineBreak = c == '\n';
            run.codepoint = static_cast<unsigned char>(c);
            run.cluster = static_cast<int>(i);
            out.push_back(run);
            ++i;
            continue;
        }

        int cp = 0;
        const int n = std::max(1, decodeUtf8(text, i, cp));
        if (cp == ' ' || cp == '\t')
        {
            appendToken(font, text, i, i + static_cast<std::size_t>(n), scale, out);
            i += static_cast<std::size_t>(n);
            continue;
        }

        const std::size_t begin = i;
        i += static_cast<std::size_t>(n);
        while (i < text.size())
        {
            const char next = text[i];
            if (next == '\n' || next == '\r')
            {
                break;
            }
            int cp2 = 0;
            const int n2 = std::max(1, decodeUtf8(text, i, cp2));
            if (cp2 == ' ' || cp2 == '\t')
            {
                break;
            }
            i += static_cast<std::size_t>(n2);
        }
        appendToken(font, text, begin, i, scale, out);
    }
}

float streamWidth(const std::vector<GlyphRun>& runs)
{
    float width = 0.f;
    for (const GlyphRun& run : runs)
    {
        width += run.advance;
    }
    return width;
}

int runClusterEnd(const std::vector<GlyphRun>& runs, std::size_t index, int textBytes)
{
    if (index + 1 < runs.size())
    {
        return runs[index + 1].cluster;
    }
    return textBytes;
}

void buildLines(
    const Font& font,
    const std::string& text,
    float fontSize,
    float wrapWidth,
    std::vector<TextLine>& outLines)
{
    outLines.clear();
    const int charSize = std::max(1, font.charSize());
    const float scale = fontSize / static_cast<float>(charSize);
    const bool wrapping = wrapWidth > 0.f;

    std::vector<GlyphRun> stream;
    placeStream(font, text, scale, stream);

    TextLine line;
    float wordW = 0.f;
    std::vector<GlyphRun> word;

    auto flushWord = [&]() {
        if (word.empty())
        {
            return;
        }
        if (wrapping && !line.runs.empty() && line.width + wordW > wrapWidth)
        {
            outLines.push_back(std::move(line));
            line = TextLine{};
        }
        for (GlyphRun& r : word)
        {
            line.width += r.advance;
            line.runs.push_back(r);
        }
        word.clear();
        wordW = 0.f;
    };

    auto breakLine = [&]() {
        flushWord();
        outLines.push_back(std::move(line));
        line = TextLine{};
    };

    for (GlyphRun& run : stream)
    {
        if (run.lineBreak)
        {
            breakLine();
            continue;
        }
        if (run.codepoint == '\r')
        {
            continue;
        }

        if (run.codepoint == ' ' || run.codepoint == '\t')
        {
            flushWord();
            if (wrapping && !line.runs.empty() && line.width + run.advance > wrapWidth)
            {
                outLines.push_back(std::move(line));
                line = TextLine{};
            }
            line.width += run.advance;
            line.runs.push_back(run);
            continue;
        }

        word.push_back(run);
        wordW += run.advance;
        if (wrapping && line.runs.empty() && wordW > wrapWidth)
        {
            flushWord();
        }
    }
    flushWord();
    if (!line.runs.empty() || outLines.empty())
    {
        outLines.push_back(std::move(line));
    }
}

void drawGlyphQuad(
    Geometry& g,
    const Glyph& glyph,
    float penX,
    float lineTop,
    float scale,
    int texW,
    int texH,
    float xOffset,
    float yOffset,
    float dx,
    float dy,
    const vector3& col,
    float a)
{
    if (glyph.w <= 0 || glyph.h <= 0)
    {
        return;
    }
    const float gw = static_cast<float>(glyph.w) * scale;
    const float gh = static_cast<float>(glyph.h) * scale;
    // xOffset / yOffset are face pixels from HarfBuzz. yOffset positive is up.
    const float x0 = penX + (static_cast<float>(glyph.offsetX) + xOffset) * scale + dx;
    const float y1 = lineTop - static_cast<float>(glyph.offsetY) * scale + yOffset * scale + dy;
    const float y0 = y1 - gh;
    float u0 = 0.f;
    float v0 = 0.f;
    float u1 = 1.f;
    float v1 = 1.f;
    glyphUv(glyph, texW, texH, u0, v0, u1, v1);
    pushQuad(g, x0, y0, x0 + gw, y1, u0, v0, u1, v1, col, a);
}

} // namespace

int decodeUtf8(const std::string& text, std::size_t i, int& codepoint)
{
    if (i >= text.size())
    {
        codepoint = 0;
        return 0;
    }
    const unsigned char c0 = static_cast<unsigned char>(text[i]);
    if (c0 < 0x80)
    {
        codepoint = c0;
        return 1;
    }
    if ((c0 & 0xE0) == 0xC0 && i + 1 < text.size())
    {
        const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
        if ((c1 & 0xC0) == 0x80)
        {
            codepoint = ((c0 & 0x1F) << 6) | (c1 & 0x3F);
            return 2;
        }
    }
    if ((c0 & 0xF0) == 0xE0 && i + 2 < text.size())
    {
        const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[i + 2]);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80)
        {
            codepoint = ((c0 & 0x0F) << 12) | ((c1 & 0x3F) << 6) | (c2 & 0x3F);
            return 3;
        }
    }
    if ((c0 & 0xF8) == 0xF0 && i + 3 < text.size())
    {
        const unsigned char c1 = static_cast<unsigned char>(text[i + 1]);
        const unsigned char c2 = static_cast<unsigned char>(text[i + 2]);
        const unsigned char c3 = static_cast<unsigned char>(text[i + 3]);
        if ((c1 & 0xC0) == 0x80 && (c2 & 0xC0) == 0x80 && (c3 & 0xC0) == 0x80)
        {
            codepoint = ((c0 & 0x07) << 18) | ((c1 & 0x3F) << 12) | ((c2 & 0x3F) << 6) | (c3 & 0x3F);
            return 4;
        }
    }
    codepoint = static_cast<int>(c0);
    return 1;
}

float measureTextWidth(const Font& font, const std::string& text, float fontSize)
{
    const int charSize = std::max(1, font.charSize());
    const float scale = fontSize / static_cast<float>(charSize);
    std::vector<GlyphRun> runs;
    placeStream(font, text, scale, runs);
    return streamWidth(runs);
}
vector2 measureTextSize(const Font& font, const std::string& text, float fontSize, float maxWidth)
{
    std::vector<TextLine> lines;
    buildLines(font, text, fontSize, maxWidth > 0.f ? maxWidth : 0.f, lines);
    if (lines.empty())
    {
        return {0.f, 0.f};
    }
    const float scale = fontSize / static_cast<float>(std::max(1, font.charSize()));
    const float lineH = static_cast<float>(font.lineHeight()) * scale;
    float maxW = 0.f;
    for (const TextLine& line : lines)
    {
        maxW = std::max(maxW, line.width);
    }
    return {maxW, lineH * static_cast<float>(lines.size())};
}

float caretXAtIndex(
    const Font& font,
    const std::string& text,
    float fontSize,
    LabelAlign align,
    float widgetW,
    int caretIndex)
{
    const int charSize = std::max(1, font.charSize());
    const float scale = fontSize / static_cast<float>(charSize);
    std::vector<GlyphRun> runs;
    placeStream(font, text, scale, runs);
    float pen = alignPenX(align, widgetW, streamWidth(runs));
    const int textBytes = static_cast<int>(text.size());
    const int idx = std::max(0, std::min(caretIndex, textBytes));
    // LTR clusters. A byte inside a ligature stays on the cluster start.
    for (std::size_t n = 0; n < runs.size(); ++n)
    {
        const GlyphRun& run = runs[n];
        if (idx <= run.cluster)
        {
            break;
        }
        if (idx < runClusterEnd(runs, n, textBytes))
        {
            break;
        }
        pen += run.advance;
    }
    return pen;
}

int caretIndexAtX(
    const Font& font,
    const std::string& text,
    float fontSize,
    LabelAlign align,
    float widgetW,
    float localX)
{
    const int charSize = std::max(1, font.charSize());
    const float scale = fontSize / static_cast<float>(charSize);
    std::vector<GlyphRun> runs;
    placeStream(font, text, scale, runs);
    float pen = alignPenX(align, widgetW, streamWidth(runs));
    if (localX <= pen)
    {
        return 0;
    }
    for (const GlyphRun& run : runs)
    {
        if (run.lineBreak || run.codepoint == '\r')
        {
            continue;
        }
        if (localX < pen + run.advance * 0.5f)
        {
            return run.cluster;
        }
        pen += run.advance;
    }
    return static_cast<int>(text.size());
}

void Label::setFont(Font* font)
{
    if (m_font == font)
    {
        return;
    }
    m_font = font;
    m_seenAtlasSerial = font ? font->atlasSerial() : 0;
    setTexture(font ? font->texture() : nullptr);
    markContentDirty();
}

void Label::setText(std::string value)
{
    textKey.clear();
    m_keyFallback.clear();
    if (text == value)
    {
        return;
    }
    text = std::move(value);
    markContentDirty();
}

void Label::setTextKey(std::string key, std::string fallback)
{
    textKey = std::move(key);
    m_keyFallback = std::move(fallback);
    if (textKey.empty())
    {
        m_keyFallback.clear();
        return;
    }
    refreshLocalizedText();
}

void Label::refreshLocalizedText()
{
    m_seenLocaleSerial = localization().serial();
    std::string value = localization().text(textKey, m_keyFallback);
    if (text != value)
    {
        text = std::move(value);
        markContentDirty();
    }
}

void Label::setFontSize(float size)
{
    const float clamped = std::max(1.f, size);
    if (fontSize == clamped)
    {
        return;
    }
    fontSize = clamped;
    markContentDirty();
}

void Label::setAlign(LabelAlign a)
{
    if (align == a)
    {
        return;
    }
    align = a;
    markContentDirty();
}

void Label::setEffect(LabelEffect e)
{
    if (effect == e)
    {
        return;
    }
    effect = e;
    markContentDirty();
}

void Label::setEffectColor(const vector3& c)
{
    if (effectColor.x == c.x && effectColor.y == c.y && effectColor.z == c.z)
    {
        return;
    }
    effectColor = c;
    markContentDirty();
}

void Label::setEffectDistance(float d)
{
    const float clamped = std::max(0.f, d);
    if (effectDistance == clamped)
    {
        return;
    }
    effectDistance = clamped;
    markContentDirty();
}

void Label::setMaxWidth(float width)
{
    const float clamped = std::max(0.f, width);
    if (maxWidth == clamped)
    {
        return;
    }
    maxWidth = clamped;
    markContentDirty();
}

void Label::prepareGeometryUpdate()
{
    if (!textKey.empty() && localization().serial() != m_seenLocaleSerial)
    {
        refreshLocalizedText();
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

void Label::onFill(Geometry& g)
{
    if (!m_font || !m_font->texture() || text.empty())
    {
        return;
    }

    if (texture != m_font->texture())
    {
        setTexture(m_font->texture());
    }

    const float scale = fontSize / static_cast<float>(std::max(1, m_font->charSize()));
    const float lineH = static_cast<float>(m_font->lineHeight()) * scale;
    const float wrapW = maxWidth > 0.f ? maxWidth : 0.f;

    std::vector<TextLine> lines;
    buildLines(*m_font, text, fontSize, wrapW, lines);
    if (lines.empty())
    {
        return;
    }

    // buildLines may grow the dynamic atlas; read page size after packing.
    m_seenAtlasSerial = m_font->atlasSerial();
    const float blockH = lineH * static_cast<float>(lines.size());
    float lineTop = h - std::max(0.f, (h - blockH) * 0.5f);
    const int texW = m_font->pageWidth() > 0 ? m_font->pageWidth() : m_font->texture()->width();
    const int texH = m_font->pageHeight() > 0 ? m_font->pageHeight() : m_font->texture()->height();
    const float dist = effectDistance;
    const float lineBoxW = wrapW > 0.f ? wrapW : w;

    auto drawPass = [&](float dx, float dy, const vector3& col) {
        float top = lineTop;
        for (const TextLine& line : lines)
        {
            float penX = alignPenX(align, lineBoxW, line.width);
            for (const GlyphRun& run : line.runs)
            {
                if (run.glyph)
                {
                    drawGlyphQuad(
                        g,
                        *run.glyph,
                        penX,
                        top,
                        scale,
                        texW,
                        texH,
                        run.xOffset,
                        run.yOffset,
                        dx,
                        dy,
                        col,
                        alpha);
                }
                penX += run.advance;
            }
            top -= lineH;
        }
    };

    if (effect == LabelEffect::Shadow)
    {
        drawPass(dist, -dist, effectColor);
    }
    else if (effect == LabelEffect::Outline)
    {
        // Outline: 4 diagonal + 4 axis offsets.
        drawPass(dist, dist, effectColor);
        drawPass(dist, -dist, effectColor);
        drawPass(-dist, dist, effectColor);
        drawPass(-dist, -dist, effectColor);
        drawPass(dist, 0.f, effectColor);
        drawPass(-dist, 0.f, effectColor);
        drawPass(0.f, dist, effectColor);
        drawPass(0.f, -dist, effectColor);
    }
    drawPass(0.f, 0.f, color);
}

} // namespace mh::ui


