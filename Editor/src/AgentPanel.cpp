#include "AgentPanel.h"

#include <imgui.h>

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <functional>
#include <system_error>
#include <utility>

namespace
{
using Item = AgentClient::Item;
using State = AgentClient::State;

const ImVec4 kDim(0.62f, 0.62f, 0.66f, 1.f);
const ImVec4 kBright(0.96f, 0.96f, 0.99f, 1.f);
const ImVec4 kGood(0.47f, 0.80f, 0.50f, 1.f);
const ImVec4 kBad(0.93f, 0.45f, 0.42f, 1.f);
const ImVec4 kWarn(0.93f, 0.76f, 0.38f, 1.f);
const ImVec4 kCode(0.72f, 0.82f, 0.94f, 1.f);

// The most of a tool's output and of a diff that is laid out: a file read whole is long.
constexpr std::size_t kMostToolText = 6000;
constexpr std::size_t kMostDiffLines = 80;
constexpr std::size_t kDiffContext = 2;
// The most of one line that is laid out. The interface lays a wrapped line out whole each
// frame it is on the window, and a line of megabytes with no end would stop the editor.
constexpr std::size_t kMostLine = 16000;

bool blank(const std::string& text)
{
    return text.find_first_not_of(" \t\r\n") == std::string::npos;
}

// A std::string as the buffer of a text field, grown as the user types.
int resizeText(ImGuiInputTextCallbackData* data)
{
    if (data->EventFlag == ImGuiInputTextFlags_CallbackResize)
    {
        auto* text = static_cast<std::string*>(data->UserData);
        text->resize(static_cast<std::size_t>(data->BufTextLen));
        data->Buf = text->data();
    }
    return 0;
}

bool inputText(const char* label, std::string& text, ImGuiInputTextFlags flags = 0)
{
    return ImGui::InputText(
        label, text.data(), text.capacity() + 1, flags | ImGuiInputTextFlags_CallbackResize, resizeText, &text);
}

bool inputLines(const char* label, std::string& text, const ImVec2& size, ImGuiInputTextFlags flags = 0)
{
    return ImGui::InputTextMultiline(
        label, text.data(), text.capacity() + 1, size, flags | ImGuiInputTextFlags_CallbackResize, resizeText, &text);
}

// The corners of the field the user writes in and of the buttons beside it, and the room
// between the field's edge and its text.
constexpr float kInputRounding = 8.f;
const ImVec2 kInputPadding(8.f, 6.f);
// The most lines of the queue that are shown, and the most files that go with a message.
constexpr std::size_t kQueueLines = 3;
constexpr std::size_t kMostFiles = 8;

int letterBytes(const char* at, const char* end)
{
    const unsigned char lead = static_cast<unsigned char>(*at);
    const int bytes = lead < 0x80 ? 1 : ((lead >> 5) == 6 ? 2 : ((lead >> 4) == 14 ? 3 : ((lead >> 3) == 30 ? 4 : 1)));
    return static_cast<int>(std::min<std::ptrdiff_t>(bytes, end - at));
}

bool wordLetter(char c)
{
    const unsigned char letter = static_cast<unsigned char>(c);
    return letter >= 0x80 || std::isalnum(letter) || letter == '_';
}

// The lines a text is drawn in when it has that much width: where each begins and ends, in
// bytes from the text's start. Broken as the interface breaks a text it wraps: at each new
// line, and before the word that would not fit, with the blanks there left out.
void layOutLines(const char* begin, const char* end, float width, std::vector<std::pair<int, int>>& lines)
{
    lines.clear();
    ImFont* font = ImGui::GetFont();
    const float scale = ImGui::GetFontSize() / font->FontSize;
    for (const char* at = begin; at < end;)
    {
        const char* lineEnd = static_cast<const char*>(std::memchr(at, '\n', static_cast<std::size_t>(end - at)));
        if (!lineEnd)
        {
            lineEnd = end;
        }
        const char* shownEnd = (lineEnd > at && lineEnd[-1] == '\r') ? lineEnd - 1 : lineEnd;
        if (at == shownEnd)
        {
            lines.emplace_back(static_cast<int>(at - begin), static_cast<int>(at - begin));
        }
        for (const char* from = at; from < shownEnd;)
        {
            const char* wrap = font->CalcWordWrapPositionA(scale, from, shownEnd, width);
            if (wrap <= from)
            {
                // Narrower than one letter: a letter a line all the same.
                wrap = from + letterBytes(from, shownEnd);
            }
            lines.emplace_back(static_cast<int>(from - begin), static_cast<int>(wrap - begin));
            from = wrap;
            while (from < shownEnd && (*from == ' ' || *from == '\t'))
            {
                ++from;
            }
        }
        at = lineEnd < end ? lineEnd + 1 : end;
    }
    if (lines.empty())
    {
        lines.emplace_back(0, 0);
    }
}

// The conversation's text as a frame draws it, for the pointer: each piece of text is a
// run, numbered in the order it is drawn within its piece of the conversation. A run knows
// where the pointer is on it, what of it is selected, and gives that to a Copy. The text of
// a run is only there while it is drawn, so everything that needs its letters is done then.
struct TextRuns
{
    using Spot = AgentPanel::TextSpot;

    // Given for the frame.
    int item = -1;
    int run = 0;
    // What is selected, the lower place first. The same twice: nothing.
    Spot from;
    Spot to;
    // The button is held since it went down on a run: the pointer is followed wherever it is.
    bool dragging = false;
    bool control = false;
    ImVec2 mouse;
    std::filesystem::path project;

    // Found in the frame. The run the pointer is on, or while dragging the nearest one,
    // and how far that is.
    float nearest = FLT_MAX;
    Spot spot;
    // A run was pressed in this frame, where, twice in a row or not, and the word there.
    bool pressed = false;
    bool pressedTwice = false;
    Spot pressedAt;
    int wordBegin = 0;
    int wordEnd = 0;
    // With the key held: the file the word under the pointer names.
    std::filesystem::path link;
    // The word last asked about, and what it named: the disk is asked once a word.
    std::string askedWord;
    std::filesystem::path askedPath;
    // What is selected, as it is drawn.
    std::string gathered;
    bool anyGathered = false;
    int gatheredItem = -1;

    std::vector<std::pair<int, int>> lines;

    void begin(int index)
    {
        item = index;
        run = 0;
    }

    void take(const char* prefix, const char* begin, const char* end)
    {
        if (anyGathered)
        {
            // A line between two runs, and an empty one between two pieces of the conversation.
            gathered += gatheredItem != item ? "\n\n" : "\n";
        }
        gathered += prefix;
        gathered.append(begin, end);
        anyGathered = true;
        gatheredItem = item;
    }

    // A line that belongs to the text and takes no room of its own here: the empty line
    // between two paragraphs, the fence of a block of code. It is in a Copy when what is
    // selected goes from before it to after it.
    void unseen(const char* words)
    {
        const Spot here{item, run++, 0};
        if (from < here && here < to)
        {
            take("", words, words + std::strlen(words));
        }
    }

    // How tall a text is in that width.
    float heightOf(const char* begin, const char* end, float width)
    {
        layOutLines(begin, end, std::max(width, 40.f), lines);
        return ImGui::GetTextLineHeight() * static_cast<float>(lines.size());
    }

    // Draws a text, wrapped to the width that is left or to `width`, where the cursor is.
    // prefix: what stands before it in a Copy that begins before it (the mark of a list's
    // entry, of a heading), and is not drawn.
    void text(const char* begin, const char* end, const char* prefix = "", float width = 0.f)
    {
        const int index = run++;
        const int length = static_cast<int>(end - begin);
        ImFont* font = ImGui::GetFont();
        const float size = ImGui::GetFontSize();
        const float lineHeight = ImGui::GetTextLineHeight();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float wide = std::max(width > 0.f ? width : ImGui::GetContentRegionAvail().x, 40.f);
        layOutLines(begin, end, wide, lines);
        const float height = lineHeight * static_cast<float>(lines.size());
        const ImVec2 corner(origin.x + wide, origin.y + height);

        // Its place in the window, and the pointer's business with it: a press on it is its
        // own, so that a drag over the text does not move the window.
        ImGui::PushID(index);
        ImGui::PushItemFlag(ImGuiItemFlags_NoNav, true);
        ImGui::InvisibleButton("##text", ImVec2(wide, height));
        ImGui::PopItemFlag();
        const bool hovered = ImGui::IsItemHovered();
        const bool pressedNow = ImGui::IsItemActivated();
        ImGui::PopID();

        const auto leftOf = [&](int line, int offset) {
            const char* lineBegin = begin + lines[static_cast<std::size_t>(line)].first;
            return origin.x + font->CalcTextSizeA(size, FLT_MAX, 0.f, lineBegin, begin + offset).x;
        };
        const auto lineAt = [&](float y) {
            return std::clamp(static_cast<int>((y - origin.y) / lineHeight), 0, static_cast<int>(lines.size()) - 1);
        };
        // The place between two letters nearest a point.
        const auto offsetAt = [&](const ImVec2& point) {
            const std::pair<int, int>& line = lines[static_cast<std::size_t>(lineAt(point.y))];
            const char* at = begin + line.first;
            const char* lineEnd = begin + line.second;
            float x = origin.x;
            while (at < lineEnd)
            {
                const int bytes = letterBytes(at, lineEnd);
                const float letter = font->CalcTextSizeA(size, FLT_MAX, 0.f, at, at + bytes).x;
                if (point.x < x + letter * 0.5f)
                {
                    break;
                }
                x += letter;
                at += bytes;
            }
            return static_cast<int>(at - begin);
        };

        // Where the pointer is: on this run, or over or under it.
        const float distance = mouse.y < origin.y ? origin.y - mouse.y : (mouse.y >= corner.y ? mouse.y - corner.y + 0.01f : 0.f);
        if ((hovered || dragging) && distance < nearest)
        {
            nearest = distance;
            spot = Spot{item, index, distance > 0.f ? (mouse.y < origin.y ? 0 : length) : offsetAt(mouse)};
        }
        const std::pair<int, int>* underline = nullptr;
        std::pair<int, int> named;
        if (hovered)
        {
            ImGui::SetMouseCursor(ImGuiMouseCursor_TextInput);
            const int at = offsetAt(mouse);
            if (pressedNow)
            {
                pressed = true;
                pressedTwice = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
                pressedAt = Spot{item, index, at};
                // The word there: its letters, or the one sign that is no letter.
                int first = std::min(at, std::max(length - 1, 0));
                int last = first;
                if (length > 0 && wordLetter(begin[first]))
                {
                    while (first > 0 && wordLetter(begin[first - 1]))
                    {
                        --first;
                    }
                    while (last < length && wordLetter(begin[last]))
                    {
                        ++last;
                    }
                }
                else if (length > 0)
                {
                    last = first + letterBytes(begin + first, end);
                }
                wordBegin = first;
                wordEnd = last;
            }
            if (control && length > 0)
            {
                // What stands between two blanks where the pointer is: a file's name, maybe.
                const auto blankAt = [&](int offset) {
                    const char c = begin[offset];
                    return c == ' ' || c == '\t' || c == '\n' || c == '\r';
                };
                int first = std::min(at, length - 1);
                if (!blankAt(first))
                {
                    int last = first;
                    while (first > 0 && !blankAt(first - 1))
                    {
                        --first;
                    }
                    while (last < length && !blankAt(last))
                    {
                        ++last;
                    }
                    const std::string word(begin + first, begin + last);
                    if (word != askedWord)
                    {
                        askedWord = word;
                        askedPath = agentPathNamed(word, project);
                    }
                    if (!askedPath.empty())
                    {
                        link = askedPath;
                        named = {first, last};
                        underline = &named;
                        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
                        ImGui::SetTooltip("Opens %s", askedPath.u8string().c_str());
                    }
                }
            }
        }

        // What of it is selected.
        const Spot runBegin{item, index, 0};
        const Spot runEnd{item, index, length};
        int selectedFrom = 0;
        int selectedTo = -1;
        if (from < to && from < runEnd && runBegin < to)
        {
            selectedFrom = from.item == item && from.run == index ? std::clamp(from.offset, 0, length) : 0;
            selectedTo = to.item == item && to.run == index ? std::clamp(to.offset, 0, length) : length;
        }
        else if (from < to && length == 0 && from < runBegin && runBegin < to)
        {
            // An empty run in the middle of what is selected: its line is in a Copy.
            selectedTo = 0;
        }
        if (selectedTo >= selectedFrom)
        {
            take(selectedFrom == 0 ? prefix : "", begin + selectedFrom, begin + selectedTo);
        }

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const ImU32 colour = ImGui::GetColorU32(ImGuiCol_Text);
        const ImU32 ground = ImGui::GetColorU32(ImGuiCol_TextSelectedBg);
        for (int line = 0; line < static_cast<int>(lines.size()); ++line)
        {
            const ImVec2 at(origin.x, origin.y + lineHeight * static_cast<float>(line));
            if (!ImGui::IsRectVisible(at, ImVec2(corner.x, at.y + lineHeight)))
            {
                continue;
            }
            const std::pair<int, int>& bounds = lines[static_cast<std::size_t>(line)];
            const int a = std::max(selectedFrom, bounds.first);
            const int b = std::min(selectedTo, bounds.second);
            if (a < b)
            {
                draw->AddRectFilled(ImVec2(leftOf(line, a), at.y), ImVec2(leftOf(line, b), at.y + lineHeight), ground);
            }
            if (bounds.first < bounds.second)
            {
                draw->AddText(font, size, at, colour, begin + bounds.first, begin + bounds.second);
            }
            if (underline)
            {
                const int u0 = std::max(underline->first, bounds.first);
                const int u1 = std::min(underline->second, bounds.second);
                if (u0 < u1)
                {
                    const float y = at.y + lineHeight - 1.f;
                    draw->AddLine(ImVec2(leftOf(line, u0), y), ImVec2(leftOf(line, u1), y), colour);
                }
            }
        }
    }
};

// The runs of the conversation that is being drawn. Null outside it: text is then only drawn.
TextRuns* g_runs = nullptr;

// Where a text is cut so that no more than `most` bytes of it are shown, between two letters.
const char* cutAt(const char* begin, const char* end, std::size_t most)
{
    if (static_cast<std::size_t>(end - begin) <= most)
    {
        return end;
    }
    const char* cut = begin + most;
    while (cut > begin && (static_cast<unsigned char>(*cut) & 0xC0u) == 0x80u)
    {
        --cut;
    }
    return cut;
}

void wrapped(const char* begin, const char* end, const char* prefix = "")
{
    // As one piece when no line of it is too long, which is nearly always.
    bool longLine = false;
    for (const char* at = begin; at < end && !longLine;)
    {
        const char* lineEnd = static_cast<const char*>(std::memchr(at, '\n', static_cast<std::size_t>(end - at)));
        if (!lineEnd)
        {
            lineEnd = end;
        }
        longLine = static_cast<std::size_t>(lineEnd - at) > kMostLine;
        at = lineEnd < end ? lineEnd + 1 : end;
    }
    // In the conversation the text is a run: the pointer selects it, and a file it names
    // is opened from it.
    const auto shown = [&](const char* from, const char* to) {
        if (g_runs)
        {
            g_runs->text(from, to, from == begin ? prefix : "");
        }
        else
        {
            ImGui::TextUnformatted(from, to);
        }
    };
    ImGui::PushTextWrapPos(0.f);
    if (!longLine)
    {
        shown(begin, end);
        ImGui::PopTextWrapPos();
        return;
    }
    for (const char* at = begin; at < end;)
    {
        const char* lineEnd = static_cast<const char*>(std::memchr(at, '\n', static_cast<std::size_t>(end - at)));
        if (!lineEnd)
        {
            lineEnd = end;
        }
        const char* shownEnd = cutAt(at, lineEnd, kMostLine);
        shown(at, shownEnd);
        if (shownEnd < lineEnd)
        {
            ImGui::TextDisabled("... %d more letters on this line", static_cast<int>(lineEnd - shownEnd));
        }
        at = lineEnd < end ? lineEnd + 1 : end;
    }
    ImGui::PopTextWrapPos();
}

void wrapped(const std::string& text)
{
    wrapped(text.data(), text.data() + text.size());
}

void wrappedColored(const ImVec4& colour, const std::string& text)
{
    ImGui::PushStyleColor(ImGuiCol_Text, colour);
    wrapped(text);
    ImGui::PopStyleColor();
}

// The agent's Markdown, as far as one letter of one weight goes: headings, lists, blocks of
// code and paragraphs. The marks of bold are left out; tables and links are shown as written.
void drawMarkdown(const std::string& text)
{
    bool code = false;
    std::string plain;
    const char* at = text.data();
    const char* const stop = at + text.size();
    const float blankWidth = ImGui::CalcTextSize(" ").x;
    while (at < stop)
    {
        const char* lineEnd = static_cast<const char*>(std::memchr(at, '\n', static_cast<std::size_t>(stop - at)));
        if (!lineEnd)
        {
            lineEnd = stop;
        }
        const char* begin = at;
        const char* end = lineEnd;
        at = lineEnd < stop ? lineEnd + 1 : stop;
        if (end > begin && end[-1] == '\r')
        {
            --end;
        }
        const char* first = begin;
        while (first < end && (*first == ' ' || *first == '\t'))
        {
            ++first;
        }
        if (end - first >= 3 && std::strncmp(first, "```", 3) == 0)
        {
            code = !code;
            if (g_runs)
            {
                // Not drawn, and in a Copy of the block: what is pasted is still the block.
                plain.assign(first, end);
                g_runs->unseen(plain.c_str());
            }
            continue;
        }
        if (code)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, kCode);
            if (begin == end)
            {
                if (g_runs)
                {
                    g_runs->text(begin, end);
                }
                else
                {
                    ImGui::TextUnformatted(" ");
                }
            }
            else
            {
                wrapped(begin, end);
            }
            ImGui::PopStyleColor();
            continue;
        }
        if (first == end)
        {
            ImGui::Dummy(ImVec2(0.f, ImGui::GetTextLineHeight() * 0.35f));
            if (g_runs)
            {
                g_runs->unseen("");
            }
            continue;
        }
        if (*first == '#')
        {
            const char* words = first;
            while (words < end && *words == '#')
            {
                ++words;
            }
            if (words < end && *words == ' ')
            {
                const std::string marks(first, words + 1);
                ImGui::PushStyleColor(ImGuiCol_Text, kBright);
                wrapped(words + 1, end, marks.c_str());
                ImGui::PopStyleColor();
                continue;
            }
        }
        const bool bullet = end - first >= 2 && (*first == '-' || *first == '*' || *first == '+') && first[1] == ' ';
        const char* words = bullet ? first + 2 : first;
        const char* shownBegin = words;
        const char* shownEnd = end;
        if (agentBoldMarksOut(words, end, plain))
        {
            shownBegin = plain.data();
            shownEnd = plain.data() + plain.size();
        }
        const float indent = static_cast<float>(first - begin) * blankWidth;
        if (indent > 0.f)
        {
            ImGui::Indent(indent);
        }
        if (bullet)
        {
            ImGui::Bullet();
            ImGui::SameLine();
        }
        if (shownBegin == shownEnd)
        {
            ImGui::TextUnformatted(" ");
        }
        else
        {
            wrapped(shownBegin, shownEnd, bullet ? "- " : "");
        }
        if (indent > 0.f)
        {
            ImGui::Unindent(indent);
        }
    }
}

using Line = std::pair<const char*, const char*>;

std::vector<Line> linesOf(const std::string& text)
{
    std::vector<Line> lines;
    const char* at = text.data();
    const char* const stop = at + text.size();
    while (at < stop)
    {
        const char* end = static_cast<const char*>(std::memchr(at, '\n', static_cast<std::size_t>(stop - at)));
        if (!end)
        {
            end = stop;
        }
        const char* shownEnd = (end > at && end[-1] == '\r') ? end - 1 : end;
        lines.emplace_back(at, shownEnd);
        at = end < stop ? end + 1 : stop;
    }
    return lines;
}

bool sameLine(const Line& a, const Line& b)
{
    return (a.second - a.first) == (b.second - b.first) &&
           std::memcmp(a.first, b.first, static_cast<std::size_t>(a.second - a.first)) == 0;
}

// What a change takes out and what it puts in. The lines the two texts begin and end with
// alike are left out but for two either side, so a file given whole shows the part that changed.
void drawDiff(const AgentClient::ToolPart& part)
{
    ImGui::TextColored(kDim, "%s%s", part.path.c_str(), part.created ? "  (new file)" : "");
    const std::vector<Line> before = linesOf(part.oldText);
    const std::vector<Line> after = linesOf(part.text);
    std::size_t head = 0;
    while (head < before.size() && head < after.size() && sameLine(before[head], after[head]))
    {
        ++head;
    }
    std::size_t tail = 0;
    while (tail < before.size() - head && tail < after.size() - head &&
           sameLine(before[before.size() - 1 - tail], after[after.size() - 1 - tail]))
    {
        ++tail;
    }
    std::string text;
    const auto line = [&](char mark, const Line& words, const ImVec4& colour) {
        text.assign(1, mark);
        text.push_back(' ');
        text.append(words.first, words.second);
        wrappedColored(colour, text);
    };
    const auto run = [&](char mark, const std::vector<Line>& lines, const ImVec4& colour) {
        const std::size_t end = lines.size() - tail;
        const std::size_t shown = std::min(end, head + kMostDiffLines);
        for (std::size_t index = head; index < shown; ++index)
        {
            line(mark, lines[index], colour);
        }
        if (shown < end)
        {
            ImGui::TextColored(kDim, "%c ... %d more lines", mark, static_cast<int>(end - shown));
        }
    };
    for (std::size_t index = head > kDiffContext ? head - kDiffContext : 0; index < head; ++index)
    {
        line(' ', before[index], kDim);
    }
    run('-', before, kBad);
    run('+', after, kGood);
    for (std::size_t index = 0; index < std::min(tail, kDiffContext); ++index)
    {
        line(' ', after[after.size() - tail + index], kDim);
    }
}

const ImVec4& statusColour(const std::string& status)
{
    if (status == "completed")
    {
        return kGood;
    }
    if (status == "failed" || status == "error")
    {
        return kBad;
    }
    if (status == "cancelled" || status == "warning")
    {
        return kWarn;
    }
    return kDim;
}

const char* statusWords(const std::string& status)
{
    if (status == "pending")
    {
        return "waiting";
    }
    if (status == "in_progress")
    {
        return "running";
    }
    if (status == "completed")
    {
        return "done";
    }
    return status.c_str();
}

// What tells one state of an item from another, for the heights kept of what is off the window.
std::size_t signatureOf(const Item& item)
{
    const std::hash<std::string> hash;
    std::size_t sum = item.text.size() * 31u + item.title.size() * 7u + item.input.size() + item.locations.size() +
                      item.attachedFiles.size() * 131u;
    sum = sum * 33u + hash(item.status);
    for (const AgentClient::ToolPart& part : item.parts)
    {
        sum = sum * 33u + part.text.size() + part.oldText.size() * 3u + part.path.size();
    }
    for (const AgentClient::PlanEntry& entry : item.plan)
    {
        sum = sum * 37u + entry.text.size() + hash(entry.status);
    }
    return sum;
}

const char* stateWords(State state)
{
    switch (state)
    {
    case State::Stopped:
        return "not running";
    case State::Starting:
        return "starting";
    case State::SignIn:
        return "wants a sign-in";
    case State::Ready:
        return "ready";
    case State::Working:
        return "working";
    case State::Failed:
        return "stopped";
    }
    return "";
}
} // namespace

const char* agentFileHint(bool picture, bool fits, bool known, bool takes)
{
    if (!picture)
    {
        return "Goes to the agent as a link to the file, which it reads by itself.";
    }
    if (!fits)
    {
        return "Too large to go as a picture: the agent is given a link to the file, which it reads by itself.";
    }
    if (!known)
    {
        return "Goes as a picture to an agent that takes pictures, and as a link to the file to any other.";
    }
    return takes ? "Goes to the agent as a picture."
                 : "This agent takes no pictures: it is given a link to the file, which it reads by itself.";
}

bool agentBoldMarksOut(const char* begin, const char* end, std::string& out)
{
    // The marks that are a pair: one with a letter after it, and the next with a letter
    // before it. Not in a span of code, and not beside a slash, where two stars are a part
    // of a name ("src/**/*.cpp").
    const std::size_t size = static_cast<std::size_t>(end - begin);
    const auto letter = [&](std::size_t at) {
        const char c = begin[at];
        return c != ' ' && c != '\t' && c != '*' && c != '/' && c != '\\';
    };
    std::vector<std::size_t> marks;
    std::size_t open = std::string::npos;
    bool code = false;
    for (std::size_t at = 0; at + 1 < size; ++at)
    {
        if (begin[at] == '`')
        {
            code = !code;
            continue;
        }
        if (code || begin[at] != '*' || begin[at + 1] != '*')
        {
            continue;
        }
        if (open == std::string::npos)
        {
            if (at + 2 < size && letter(at + 2))
            {
                open = at;
            }
        }
        else if (at > open + 2 && letter(at - 1))
        {
            marks.push_back(open);
            marks.push_back(at);
            open = std::string::npos;
        }
        ++at;
    }
    if (marks.empty())
    {
        return false;
    }
    out.clear();
    std::size_t from = 0;
    for (const std::size_t mark : marks)
    {
        out.append(begin + from, begin + mark);
        from = mark + 2;
    }
    out.append(begin + from, end);
    return true;
}

std::filesystem::path agentPathNamed(const std::string& given, const std::filesystem::path& project)
{
    std::string word = given;
    // A Markdown link: what is between its round brackets.
    if (const std::size_t open = word.find("]("); open != std::string::npos)
    {
        const std::size_t close = word.find(')', open + 2);
        word = word.substr(open + 2, close == std::string::npos ? std::string::npos : close - open - 2);
    }
    // The marks round it.
    static const std::string kBefore = "\"'`([{<*";
    static const std::string kAfter = "\"'`)]}>*.,;:!?";
    while (!word.empty() && kBefore.find(word.front()) != std::string::npos)
    {
        word.erase(word.begin());
    }
    while (!word.empty() && kAfter.find(word.back()) != std::string::npos)
    {
        word.pop_back();
    }
    if (word.compare(0, 7, "file://") == 0)
    {
        // An address of a file: its path, with what was written as %20 a blank again.
        std::string path;
        for (std::size_t at = 7; at < word.size(); ++at)
        {
            if (word[at] == '%' && at + 2 < word.size() && std::isxdigit(static_cast<unsigned char>(word[at + 1])) &&
                std::isxdigit(static_cast<unsigned char>(word[at + 2])))
            {
                path.push_back(static_cast<char>(std::stoi(word.substr(at + 1, 2), nullptr, 16)));
                at += 2;
            }
            else
            {
                path.push_back(word[at]);
            }
        }
        // "/C:/folder" is C:/folder.
        if (path.size() > 2 && path[0] == '/' && path[2] == ':')
        {
            path.erase(path.begin());
        }
        word = path;
    }
    // Something of a path about it, and no address of another kind.
    if (word.size() < 2 || word.size() > 1024 || word.find("://") != std::string::npos ||
        word.find_first_of("./\\") == std::string::npos)
    {
        return {};
    }
    // No byte that is no letter: the "%00" of an address would end the name early for the
    // system, after the name was judged by all of it.
    for (const char letter : word)
    {
        if (static_cast<unsigned char>(letter) < 0x20 || letter == 0x7F)
        {
            return {};
        }
    }
    // No name of another machine ("//host/share", "\\\\host\\share"): asking whether it is there
    // reaches out to that machine, as the user, and waits for it.
    const auto separator = [](char letter) { return letter == '/' || letter == '\\'; };
    if (separator(word[0]) && separator(word[1]))
    {
        return {};
    }
    const auto there = [&](const std::string& name) -> std::filesystem::path {
        if (name.empty())
        {
            return {};
        }
        try
        {
            std::filesystem::path path = std::filesystem::u8path(name);
            if (path.is_relative())
            {
                if (project.empty())
                {
                    return {};
                }
                path = project / path;
            }
            path = path.lexically_normal();
            // "src/" is the folder src.
            if (!path.has_filename() && path.has_parent_path())
            {
                path = path.parent_path();
            }
            std::error_code ec;
            return std::filesystem::exists(path, ec) && !ec ? path : std::filesystem::path();
        }
        catch (const std::exception&)
        {
            // Not a name the system makes a path of.
            return {};
        }
    };
    std::filesystem::path found = there(word);
    // A place in the file after its name: "a.cpp#L42", "a.cpp:42", "a.cpp:42:7", "a.cpp(42".
    if (found.empty())
    {
        if (const std::size_t hash = word.rfind('#'); hash != std::string::npos && hash > 0)
        {
            found = there(word.substr(0, hash));
        }
    }
    for (int times = 0; times < 2 && found.empty(); ++times)
    {
        const std::size_t mark = word.find_last_of(":(");
        if (mark == std::string::npos || mark < 2 || mark + 1 >= word.size() ||
            word.find_first_not_of("0123456789", mark + 1) != std::string::npos)
        {
            break;
        }
        word.erase(mark);
        found = there(word);
    }
    return found;
}

AgentSettings& AgentPanel::settings()
{
    if (!m_settingsRead)
    {
        m_settingsRead = true;
        if (load)
        {
            m_settings = load();
        }
        m_synced = m_settings;
    }
    return m_settings;
}

void AgentPanel::refreshSettings()
{
    settings();
    if (!load)
    {
        return;
    }
    // A file with no agent where there were some is taken as one that could not be read:
    // nothing is dropped for it.
    const AgentSettings theirs = load();
    if (theirs.agents.empty() && !m_synced.agents.empty())
    {
        return;
    }
    m_settings = mergeAgentSettings(m_synced, m_settings, theirs);
    m_synced = theirs;
    // The fields show the agent as it is now, or the first when the one edited is gone.
    pickForEdit(m_settings.find(m_editing) ? m_editing
                                           : (m_settings.agents.empty() ? std::string() : m_settings.agents.front().name));
}

void AgentPanel::storeSettings()
{
    // Another editor that is open may have written the file since this one read it.
    refreshSettings();
    if (save)
    {
        save(m_settings);
    }
    // What the file gives back of what was just written: an agent that has no command yet
    // is not read from it. Kept as written, such an agent would be missing from the file at
    // the next reading and be taken for one another editor took out.
    m_synced = agentSettingsFromJson(agentSettingsToJson(m_settings));
}

void AgentPanel::openSettings()
{
    m_settingsOpen = true;
}

void AgentPanel::shutdown()
{
    m_client.stop();
}

namespace
{
// A project's folder as what is kept names it.
std::string projectKey(const std::filesystem::path& project)
{
    return project.lexically_normal().generic_u8string();
}

// A moment as the day and the time of this computer ("2026-12-30 14:05"). Empty for none.
std::string dateOf(long long seconds)
{
    if (seconds <= 0)
    {
        return std::string();
    }
    const std::time_t moment = static_cast<std::time_t>(seconds);
    std::tm local{};
#ifdef _WIN32
    if (localtime_s(&local, &moment) != 0)
    {
        return std::string();
    }
#else
    if (!localtime_r(&moment, &local))
    {
        return std::string();
    }
#endif
    char text[32] = "";
    return std::strftime(text, sizeof(text), "%Y-%m-%d %H:%M", &local) > 0 ? std::string(text) : std::string();
}
} // namespace

void AgentPanel::readKept()
{
    if (m_keptRead)
    {
        return;
    }
    m_keptRead = true;
    if (loadKept)
    {
        m_kept = loadKept();
        // Shown when the editor was last closed: shown again.
        open = open || m_kept.open;
    }
    m_kept.open = open;
}

void AgentPanel::storeKept(const std::function<bool(AgentPanelKept&)>& change)
{
    // Over what the file has now: another editor that is open keeps its own there.
    AgentPanelKept now = loadKept ? loadKept() : m_kept;
    now.open = m_kept.open;
    const bool changed = change(now);
    m_kept = now;
    if (changed && saveKept)
    {
        saveKept(now);
    }
}

const AgentKeptSession* AgentPanel::keptSession(const AgentPanelContext& context)
{
    readKept();
    const AgentProfile* profile = settings().current();
    return profile ? m_kept.find(projectKey(context.project), profile->name) : nullptr;
}

std::vector<AgentKeptSession> AgentPanel::keptSessions(const AgentPanelContext& context)
{
    readKept();
    const AgentProfile* profile = settings().current();
    return profile ? m_kept.of(projectKey(context.project), profile->name) : std::vector<AgentKeptSession>();
}

void AgentPanel::keepSession(const AgentPanelContext& context)
{
    const State state = m_client.state();
    if ((state != State::Ready && state != State::Working) || m_client.sessionId().empty() || m_client.revision() == m_keptRevision)
    {
        return;
    }
    m_keptRevision = m_client.revision();
    // A conversation is one to go on with once the user has said something in it. It is
    // known by its first words.
    const Item* first = nullptr;
    for (const Item& item : m_client.items())
    {
        if (item.kind == Item::Kind::User)
        {
            first = &item;
            break;
        }
    }
    if (!first)
    {
        return;
    }
    AgentKeptSession session;
    session.project = projectKey(context.project);
    session.agent = m_runningName;
    session.sessionId = m_client.sessionId();
    const char* begin = first->text.data();
    const std::size_t line = std::min(first->text.find('\n'), first->text.size());
    session.title.assign(begin, cutAt(begin, begin + line, 80));
    if (session.title.empty() && !first->attached.empty())
    {
        session.title = "[" + first->attached.front() + "]";
    }
    const AgentKeptSession* have = m_kept.find(session.project, session.agent);
    if (have && have->sessionId == session.sessionId && have->title == session.title)
    {
        return;
    }
    session.when = static_cast<long long>(
        std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
    storeKept([&](AgentPanelKept& kept) { return kept.keep(session); });
}

bool AgentPanel::start(const AgentPanelContext& context, const std::string& resume)
{
    m_resumeAsked = !resume.empty();
    const AgentProfile* profile = settings().current();
    if (!profile)
    {
        m_startError = "No agent is set up.";
        return false;
    }
    AgentClient::Settings wanted;
    wanted.launch.program = profile->command;
    wanted.launch.arguments = profile->arguments;
    wanted.launch.environment = profile->environment;
    wanted.project = context.project;
    wanted.clientVersion = context.editorVersion;
    wanted.resumeSession = resume;
    m_keptRevision = 0;
    m_mcpNote.clear();
    if (context.mcpServers)
    {
        wanted.mcpServers = context.mcpServers(m_mcpNote);
    }
    m_runningName = profile->name;
    m_startError.clear();
    m_shown.clear();
    m_forceEnd = 3;
    if (!m_client.start(wanted, m_startError))
    {
        return false;
    }
    m_startedAt = std::chrono::steady_clock::now();
    return true;
}

void AgentPanel::submit(const AgentPanelContext& context, const std::string& words, const std::vector<AgentClient::Attachment>& files)
{
    if (blank(words) && files.empty())
    {
        return;
    }
    // Back where the user can send it again: what could not go.
    const auto back = [&]() {
        // Before what is being written, and through setWritten: a field that is being
        // written in would write its own text over what is put in it.
        setWritten(blank(m_input) ? words : (blank(words) ? m_input : words + "\n\n" + m_input));
        m_attached.insert(m_attached.begin(), files.begin(), files.end());
    };
    switch (m_client.state())
    {
    case State::Ready:
    {
        std::string error;
        if (m_client.prompt(words, error, m_tellSelection ? context.selection : std::string(), files))
        {
            m_startError.clear();
            m_forceEnd = 3;
        }
        else
        {
            m_startError = error;
            back();
        }
        return;
    }
    case State::Stopped:
    case State::Failed:
        // The agent is started for the user, and the text goes to it when it is ready.
        if (start(context))
        {
            m_waiting = words;
            m_waitingFiles = files;
        }
        else
        {
            back();
        }
        return;
    case State::Starting:
    case State::SignIn:
        m_waiting = m_waiting.empty() ? words : (blank(words) ? m_waiting : m_waiting + "\n\n" + words);
        m_waitingFiles.insert(m_waitingFiles.end(), files.begin(), files.end());
        return;
    case State::Working:
        // The agent is answering: the message waits its turn, after those that wait already.
        m_queue.push_back(Queued{words, files});
        return;
    }
}

void AgentPanel::setWritten(std::string words)
{
    if (words == m_input)
    {
        return;
    }
    m_input = std::move(words);
    ++m_inputEpoch;
    m_focusInput = m_focusInput || m_inputActive;
}

void AgentPanel::sendWaiting(const AgentPanelContext& context)
{
    if (m_waiting.empty() && m_waitingFiles.empty())
    {
        return;
    }
    const State state = m_client.state();
    // The conversation asked for did not come back and the agent began another: what was
    // written for the one is not sent to the other by itself.
    const bool another = state == State::Ready && m_resumeAsked && !m_client.resumed();
    if (state == State::Ready)
    {
        m_resumeAsked = false;
    }
    if (state == State::Ready && !another)
    {
        const std::string words = std::move(m_waiting);
        const std::vector<AgentClient::Attachment> files = std::move(m_waitingFiles);
        m_waiting.clear();
        m_waitingFiles.clear();
        submit(context, words, files);
    }
    else if (another || state == State::Failed || state == State::Stopped)
    {
        // Not sent: back where the user can send it again.
        setWritten(m_input.empty() ? m_waiting : (m_waiting.empty() ? m_input : m_waiting + "\n\n" + m_input));
        m_attached.insert(m_attached.begin(), m_waitingFiles.begin(), m_waitingFiles.end());
        m_waiting.clear();
        m_waitingFiles.clear();
    }
}

void AgentPanel::sendQueued(const AgentPanelContext& context)
{
    if (m_queue.empty())
    {
        return;
    }
    const State state = m_client.state();
    // A turn the agent could not take at all (its limit of use, its service away): the next
    // message would go the same way, and the one after it.
    const bool refused = state == State::Ready && m_client.stopReason() == "error";
    if (state == State::Ready && !refused)
    {
        // The turn ended, by itself or stopped by the user: the next message goes, one a turn.
        const Queued next = std::move(m_queue.front());
        m_queue.erase(m_queue.begin());
        const std::string written = m_input;
        const std::vector<AgentClient::Attachment> attachedNow = std::move(m_attached);
        m_input.clear();
        m_attached.clear();
        submit(context, next.words, next.files);
        // What did not go is what submit left in the field: what was being written comes
        // after it. What went leaves the field as it was.
        std::string now = m_input;
        if (!blank(written))
        {
            now = blank(now) ? written : now + "\n\n" + written;
        }
        m_input = written;
        setWritten(now);
        m_attached.insert(m_attached.end(), attachedNow.begin(), attachedNow.end());
    }
    else if (refused || state == State::Failed || state == State::Stopped)
    {
        // The agent is gone, or takes no message: what waited is back where the user can send
        // it again, before what was being written.
        std::string words;
        std::vector<AgentClient::Attachment> files;
        for (const Queued& queued : m_queue)
        {
            if (!blank(queued.words))
            {
                words += (words.empty() ? "" : "\n\n") + queued.words;
            }
            files.insert(files.end(), queued.files.begin(), queued.files.end());
        }
        m_queue.clear();
        if (!blank(m_input))
        {
            words += (words.empty() ? "" : "\n\n") + m_input;
        }
        setWritten(words);
        m_attached.insert(m_attached.begin(), files.begin(), files.end());
    }
}

void AgentPanel::attach(const std::filesystem::path& file)
{
    std::error_code ec;
    const std::string name = file.filename().u8string();
    if (!std::filesystem::is_regular_file(file, ec))
    {
        m_attachNote = std::filesystem::is_directory(file, ec) ? name + " is a folder: a file goes with a message, not a folder."
                                                              : name + " is not a file that is there.";
        return;
    }
    for (const AgentClient::Attachment& have : m_attached)
    {
        if (std::filesystem::equivalent(have.file, file, ec) && !ec)
        {
            m_attachNote.clear();
            return;
        }
    }
    if (m_attached.size() >= kMostFiles)
    {
        m_attachNote = "No more than " + std::to_string(kMostFiles) + " files go with a message.";
        return;
    }
    m_attached.push_back(AgentClient::Attachment{file});
    m_attachNote.clear();
    m_focusInput = true;
}

void AgentPanel::takeDropped(const AgentPanelContext& context)
{
    if (context.droppedFiles.empty())
    {
        return;
    }
    // Those let go of over this window. Called between its Begin and End.
    const ImVec2 low = ImGui::GetWindowPos();
    const ImVec2 size = ImGui::GetWindowSize();
    if (context.dropX < low.x || context.dropY < low.y || context.dropX >= low.x + size.x || context.dropY >= low.y + size.y)
    {
        return;
    }
    for (const std::filesystem::path& file : context.droppedFiles)
    {
        attach(file);
    }
}

float AgentPanel::inputAreaHeight() const
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float line = ImGui::GetTextLineHeightWithSpacing();
    const std::size_t queueLines = std::min(m_queue.size(), kQueueLines) + (m_queue.size() > kQueueLines ? 1u : 0u);
    const std::size_t lines = commandHints().size() + queueLines + (m_attached.empty() ? 0u : 1u) + (m_attachNote.empty() ? 0u : 1u);
    const float inputHeight = ImGui::GetTextLineHeight() * 3.f + kInputPadding.y * 2.f;
    return inputHeight + ImGui::GetFrameHeightWithSpacing() + style.ItemSpacing.y * 2.f + static_cast<float>(lines) * line;
}

void AgentPanel::beginText(const AgentPanelContext& context)
{
    static TextRuns runs;
    const bool lower = m_selectFrom < m_selectTo;
    runs.item = -1;
    runs.run = 0;
    runs.from = lower ? m_selectFrom : m_selectTo;
    runs.to = lower ? m_selectTo : m_selectFrom;
    runs.dragging = m_selecting;
    runs.control = ImGui::GetIO().KeyCtrl;
    runs.mouse = ImGui::GetIO().MousePos;
    runs.project = context.project;
    runs.nearest = FLT_MAX;
    runs.pressed = false;
    runs.pressedTwice = false;
    runs.link.clear();
    runs.gathered.clear();
    runs.anyGathered = false;
    runs.gatheredItem = -1;
    g_runs = &runs;
}

void AgentPanel::endText(const AgentPanelContext& context)
{
    TextRuns* runs = g_runs;
    g_runs = nullptr;
    if (!runs)
    {
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    if (runs->pressed)
    {
        if (runs->control && !runs->link.empty())
        {
            // The file the word names, and no selection begun by it.
            if (context.openPath)
            {
                context.openPath(runs->link);
            }
            m_selecting = false;
        }
        else if (runs->pressedTwice)
        {
            m_selectFrom = TextSpot{runs->pressedAt.item, runs->pressedAt.run, runs->wordBegin};
            m_selectTo = TextSpot{runs->pressedAt.item, runs->pressedAt.run, runs->wordEnd};
            m_selecting = false;
        }
        else
        {
            m_selectFrom = runs->pressedAt;
            m_selectTo = runs->pressedAt;
            m_selecting = true;
        }
    }
    else if (m_selecting)
    {
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            m_selecting = false;
        }
        else if (runs->nearest < FLT_MAX)
        {
            m_selectTo = runs->spot;
            // Past the top or the bottom of what shows: the conversation follows the pointer.
            const float top = ImGui::GetWindowPos().y;
            const float bottom = top + ImGui::GetWindowSize().y;
            if (io.MousePos.y < top)
            {
                ImGui::SetScrollY(std::max(ImGui::GetScrollY() - 12.f, 0.f));
            }
            else if (io.MousePos.y > bottom)
            {
                ImGui::SetScrollY(std::min(ImGui::GetScrollY() + 12.f, ImGui::GetScrollMaxY()));
            }
        }
    }
    else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered() && !ImGui::IsAnyItemHovered())
    {
        // A press on the conversation where there is no text: nothing is selected.
        m_selectTo = m_selectFrom;
    }
    // Escape lets go of what is selected.
    if (!(m_selectFrom == m_selectTo) && !m_selecting && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) &&
        ImGui::IsKeyPressed(ImGuiKey_Escape, false))
    {
        m_selectTo = m_selectFrom;
    }
    const bool selected = !(m_selectFrom == m_selectTo);
    m_selectedText = selected ? runs->gathered : std::string();
    // Copy: the key, with the conversation the window the keys go to and no field being
    // written in, or the menu. What is selected and off the window has no text until it is
    // drawn, so a Copy is asked for in one frame and taken in the next, which draws all of it.
    const bool ours = selected && !io.WantTextInput && ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows);
    m_wantsCopyKey = ours;
    const bool key = ours && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_C);
    if (m_copyNow)
    {
        if (!m_selectedText.empty())
        {
            ImGui::SetClipboardText(m_selectedText.c_str());
        }
        m_copyNow = false;
    }
    if (key || m_copyAsked)
    {
        m_copyNow = selected;
        m_copyAsked = false;
    }
}

void AgentPanel::draw(const AgentPanelContext& context)
{
    // Said anew by the conversation when it is drawn with the keys and something selected.
    m_wantsCopyKey = false;
    m_picture = context.picture;
    settings();
    readKept();
    m_client.update();
    keepSession(context);
    sendWaiting(context);
    sendQueued(context);
    drawSettingsWindow(context);
    // Whether it is shown is kept for the next run of the editor.
    if (open != m_kept.open)
    {
        m_kept.open = open;
        storeKept([](AgentPanelKept&) { return true; });
    }
    if (!open)
    {
        return;
    }
    ImGui::SetNextWindowSize(ImVec2(440.f, 620.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Agent", &open))
    {
        ImGui::End();
        return;
    }
    takeDropped(context);
    drawHeader(context);
    drawOptions();

    // What is written and read is in the conversation's font, and so are the heights below.
    if (context.textFont)
    {
        ImGui::PushFont(context.textFont);
    }
    // Under the conversation: the commands hinted at, the queue, the files, the input and
    // the line under it.
    const float below = inputAreaHeight();
    if (ImGui::BeginChild("conversation", ImVec2(0.f, -below), ImGuiChildFlags_Borders))
    {
        // What the agent's state asks of the user comes last, next to where they write.
        beginText(context);
        drawConversation();
        endText(context);
        drawState(context);
        const AgentClient::State state = m_client.state();
        if (state != m_shownState)
        {
            m_shownState = state;
            m_forceEnd = 3;
        }
        // Kept at the end while the user is there, and brought to it by what they send and by
        // a change of state. (Both numbers are of the frame before, so text that has just
        // come does not count as scrolled.)
        // Not while a selection is dragged, which takes the conversation where the pointer goes.
        if (m_forceEnd > 0 || (!m_selecting && ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.f))
        {
            ImGui::SetScrollHereY(1.f);
        }
        if (m_forceEnd > 0)
        {
            --m_forceEnd;
        }
    }
    ImGui::EndChild();
    drawInput(context);
    if (context.textFont)
    {
        ImGui::PopFont();
    }
    ImGui::End();
}

void AgentPanel::drawHeader(const AgentPanelContext& context)
{
    const State state = m_client.state();
    const bool runs = state != State::Stopped && state != State::Failed;
    const AgentProfile* current = m_settings.current();

    ImGui::SetNextItemWidth(std::min(190.f, ImGui::GetContentRegionAvail().x * 0.45f));
    if (ImGui::BeginCombo("##agent", current ? current->name.c_str() : "No agent"))
    {
        std::string picked;
        for (const AgentProfile& agent : m_settings.agents)
        {
            if (ImGui::Selectable(agent.name.c_str(), current && agent.name == current->name))
            {
                picked = agent.name;
            }
        }
        if (!m_settings.agents.empty())
        {
            ImGui::Separator();
        }
        if (ImGui::Selectable("Set up agents..."))
        {
            m_settingsOpen = true;
        }
        ImGui::EndCombo();
        if (!picked.empty() && picked != m_settings.chosen)
        {
            m_settings.chosen = picked;
            storeSettings();
        }
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The agent that Start runs. One that already runs goes on until it is stopped.");
    }
    ImGui::SameLine();
    if (runs)
    {
        if (ImGui::Button("Stop agent"))
        {
            m_client.stop();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Ends the agent's program. The conversation stays to be read, and Start begins a new one.");
        }
    }
    else
    {
        ImGui::BeginDisabled(current == nullptr);
        if (ImGui::Button("Start"))
        {
            start(context);
        }
        ImGui::EndDisabled();
    }
    ImGui::SameLine();
    if (runs || state == State::Failed)
    {
        const std::string& name = m_client.agentName().empty() ? m_runningName : m_client.agentName();
        ImGui::TextColored(state == State::Failed ? kBad : kDim, "%s: %s", name.c_str(), stateWords(state));
    }
    else
    {
        ImGui::TextColored(kDim, "%s", stateWords(state));
    }
}

void AgentPanel::drawOptions()
{
    const State state = m_client.state();
    if (state != State::Ready && state != State::Working)
    {
        return;
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float available = ImGui::GetContentRegionAvail().x;
    float used = 0.f;
    // One beside another while they fit, then on the next line.
    const auto place = [&](float width) {
        if (used > 0.f && used + width <= available)
        {
            ImGui::SameLine();
        }
        else
        {
            used = 0.f;
        }
        used += width + style.ItemSpacing.x;
    };
    // The answer of the agent changes the list, so what was picked is asked for after the loop.
    std::string pickedOption;
    std::string pickedValue;
    std::string toggled;
    bool toggledOn = false;
    ImGui::PushID("options");
    for (const AgentClient::Option& option : m_client.options())
    {
        ImGui::PushID(option.id.c_str());
        if (option.toggle)
        {
            place(ImGui::CalcTextSize(option.name.c_str()).x + ImGui::GetFrameHeight() + style.ItemInnerSpacing.x);
            bool on = option.on;
            if (ImGui::Checkbox(option.name.c_str(), &on))
            {
                toggled = option.id;
                toggledOn = on;
            }
        }
        else
        {
            const char* shown = option.value.c_str();
            for (const AgentClient::Choice& choice : option.choices)
            {
                if (choice.value == option.value)
                {
                    shown = choice.name.c_str();
                }
            }
            const float comboWidth =
                std::min(200.f, ImGui::CalcTextSize(shown).x + ImGui::GetFrameHeight() + style.FramePadding.x * 3.f);
            place(comboWidth);
            ImGui::SetNextItemWidth(comboWidth);
            if (ImGui::BeginCombo("##choice", shown))
            {
                const std::string* group = nullptr;
                for (const AgentClient::Choice& choice : option.choices)
                {
                    if (!choice.group.empty() && (!group || *group != choice.group))
                    {
                        ImGui::TextDisabled("%s", choice.group.c_str());
                        group = &choice.group;
                    }
                    if (ImGui::Selectable(choice.name.c_str(), choice.value == option.value))
                    {
                        pickedOption = option.id;
                        pickedValue = choice.value;
                    }
                    if (!choice.description.empty() && ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("%s", choice.description.c_str());
                    }
                }
                ImGui::EndCombo();
            }
        }
        if (ImGui::IsItemHovered())
        {
            if (option.description.empty())
            {
                ImGui::SetTooltip("%s", option.name.c_str());
            }
            else
            {
                ImGui::SetTooltip("%s: %s", option.name.c_str(), option.description.c_str());
            }
        }
        ImGui::PopID();
    }
    ImGui::PopID();
    if (!pickedOption.empty())
    {
        m_client.setOption(pickedOption, pickedValue);
    }
    if (!toggled.empty())
    {
        m_client.setSwitch(toggled, toggledOn);
    }
}

void AgentPanel::drawState(const AgentPanelContext& context)
{
    const State state = m_client.state();
    if (!m_startError.empty())
    {
        wrappedColored(kBad, m_startError);
    }
    if (!m_mcpNote.empty() && state != State::Stopped)
    {
        wrappedColored(kWarn, m_mcpNote);
    }
    // The conversation kept for this agent in this project: gone on with when the agent
    // brings it back.
    if (state == State::Stopped || state == State::Failed)
    {
        const std::vector<AgentKeptSession> earlier = keptSessions(context);
        if (!earlier.empty())
        {
            wrappedColored(
                kDim, "Earlier conversations with " + earlier.front().agent +
                          " in this project, the last one first. One chosen is gone on with; a message written below begins a new one.");
            // No taller than five of them: the others are a scroll away.
            const float row = ImGui::GetTextLineHeightWithSpacing();
            const float height = static_cast<float>(std::min<std::size_t>(earlier.size(), 5)) * row + ImGui::GetStyle().WindowPadding.y * 2.f;
            std::string goOn;
            std::string forget;
            if (ImGui::BeginChild("earlier", ImVec2(0.f, height), ImGuiChildFlags_Borders))
            {
                for (std::size_t index = 0; index < earlier.size(); ++index)
                {
                    const AgentKeptSession& session = earlier[index];
                    ImGui::PushID(static_cast<int>(index));
                    if (ImGui::SmallButton("x##forget"))
                    {
                        forget = session.sessionId;
                    }
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("Takes it out of this list. What the agent keeps of it is the agent's.");
                    }
                    ImGui::SameLine();
                    const std::string when = dateOf(session.when);
                    if (!when.empty())
                    {
                        ImGui::TextColored(kDim, "%s", when.c_str());
                        ImGui::SameLine();
                    }
                    const std::string label = (session.title.empty() ? std::string("(no words)") : session.title) + "##" + session.sessionId;
                    if (ImGui::Selectable(label.c_str()))
                    {
                        goOn = session.sessionId;
                    }
                    if (ImGui::IsItemHovered())
                    {
                        ImGui::SetTooltip("Starts the agent and asks it to bring this conversation back.");
                    }
                    ImGui::PopID();
                }
            }
            ImGui::EndChild();
            if (!goOn.empty())
            {
                start(context, goOn);
            }
            else if (!forget.empty())
            {
                const std::string project = projectKey(context.project);
                const std::string agent = earlier.front().agent;
                storeKept([&](AgentPanelKept& kept) { return kept.forget(project, agent, forget); });
            }
        }
    }
    switch (state)
    {
    case State::Stopped:
        if (m_settings.agents.empty())
        {
            wrapped(std::string("No agent is set up yet. An agent is a program of yours, such as a coding assistant's "
                                "command line tool, that the editor starts in the project's folder and talks to."));
            if (ImGui::Button("Set up agents..."))
            {
                m_settingsOpen = true;
            }
        }
        else if (m_client.items().empty())
        {
            wrappedColored(kDim, "Write below to start the agent, or press Start.");
        }
        break;
    case State::Starting:
    {
        const auto waited = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::steady_clock::now() - m_startedAt);
        ImGui::TextColored(kDim, "Starting %s... %d s", m_runningName.c_str(), static_cast<int>(waited.count()));
        if (waited.count() >= 5)
        {
            wrappedColored(kDim, "An agent that is fetched the first time it is asked for takes a while to answer.");
        }
        if (!m_client.log().empty())
        {
            wrappedColored(kDim, m_client.log().back());
        }
        if (!m_waiting.empty())
        {
            wrappedColored(kDim, "Your message goes to it when it is ready.");
        }
        break;
    }
    case State::SignIn:
    {
        wrapped(std::string("The agent wants you to sign in."));
        if (!m_client.error().empty())
        {
            wrappedColored(kBad, m_client.error());
        }
        std::string picked;
        for (const AgentClient::SignInMethod& method : m_client.signInMethods())
        {
            ImGui::PushID(method.id.c_str());
            if (method.type == "agent")
            {
                if (ImGui::Button(method.name.empty() ? method.id.c_str() : method.name.c_str()))
                {
                    picked = method.id;
                }
                if (!method.description.empty())
                {
                    ImGui::SameLine();
                    wrappedColored(kDim, method.description);
                }
            }
            else
            {
                wrappedColored(kDim, (method.name.empty() ? method.id : method.name) +
                                         ": done in the agent's own program. Sign in there, then start it again.");
            }
            ImGui::PopID();
        }
        if (!picked.empty())
        {
            std::string error;
            if (!m_client.signIn(picked, error))
            {
                m_startError = error;
            }
        }
        break;
    }
    case State::Failed:
        wrappedColored(kBad, m_client.error());
        if (ImGui::Button("Start again"))
        {
            start(context);
        }
        if (!m_client.log().empty() && ImGui::TreeNode("What the program wrote"))
        {
            for (const std::string& line : m_client.log())
            {
                wrappedColored(kDim, line);
            }
            ImGui::TreePop();
        }
        break;
    case State::Ready:
    case State::Working:
        break;
    }
}

void AgentPanel::drawPermission(const AgentClient::Permission& permission)
{
    ImGui::PushID(permission.key);
    wrappedColored(kWarn, "The agent asks before it goes on:");
    std::string picked;
    // Side by side while they fit: in a narrow panel the next one begins another line, and
    // every answer stays in reach.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
    for (std::size_t index = 0; index < permission.choices.size(); ++index)
    {
        const AgentClient::PermissionChoice& choice = permission.choices[index];
        const char* label = choice.name.empty() ? choice.id.c_str() : choice.name.c_str();
        if (index > 0)
        {
            const float width = ImGui::CalcTextSize(label, nullptr, true).x + style.FramePadding.x * 2.f;
            if (ImGui::GetItemRectMax().x + style.ItemSpacing.x + width <= right)
            {
                ImGui::SameLine();
            }
        }
        ImGui::PushID(static_cast<int>(index));
        if (ImGui::Button(label))
        {
            picked = choice.id;
        }
        ImGui::PopID();
    }
    ImGui::PopID();
    if (!picked.empty())
    {
        m_client.answerPermission(permission.key, picked);
    }
}

void AgentPanel::drawItem(const Item& item, std::size_t, float width)
{
    switch (item.kind)
    {
    case Item::Kind::User:
    {
        // The user's words on a ground of their own, to tell the turns apart.
        const float pad = 6.f;
        const ImVec2 at = ImGui::GetCursorScreenPos();
        const char* begin = item.text.data();
        const char* end = cutAt(begin, begin + item.text.size(), kMostLine);
        const float inner = std::max(width - pad * 2.f, 40.f);
        // The files that went with the words, on a line under them.
        std::string files;
        for (const std::string& name : item.attached)
        {
            files += (files.empty() ? "[" : "  [") + name + "]";
        }
        const bool words = begin < end;
        float height = 0.f;
        if (g_runs)
        {
            height = (words ? g_runs->heightOf(begin, end, inner) : 0.f) +
                     (files.empty() ? 0.f : g_runs->heightOf(files.data(), files.data() + files.size(), inner));
        }
        else
        {
            height = (words ? ImGui::CalcTextSize(begin, end, false, inner).y : 0.f) +
                     (files.empty() ? 0.f : ImGui::CalcTextSize(files.data(), files.data() + files.size(), false, inner).y);
        }
        // The pictures among the files, each shown in a square of its own under the names:
        // of one size whatever the picture's, so the message is as tall before the picture
        // is read as after.
        constexpr float kSquare = 72.f;
        constexpr float kBetween = 6.f;
        std::vector<std::size_t> pictures;
        for (std::size_t index = 0; index < item.attachedFiles.size(); ++index)
        {
            if (!AgentClient::imageType(item.attachedFiles[index]).empty())
            {
                pictures.push_back(index);
            }
        }
        const int inRow = std::max(1, static_cast<int>((inner + kBetween) / (kSquare + kBetween)));
        const int rows = pictures.empty() ? 0 : (static_cast<int>(pictures.size()) + inRow - 1) / inRow;
        const float picturesTop = height + kBetween;
        if (rows > 0)
        {
            height += kBetween + static_cast<float>(rows) * kSquare + static_cast<float>(rows - 1) * kBetween;
        }
        ImGui::GetWindowDrawList()->AddRectFilled(
            at, ImVec2(at.x + width, at.y + height + pad * 2.f), IM_COL32(50, 56, 70, 255), 4.f);
        ImGui::SetCursorScreenPos(ImVec2(at.x + pad, at.y + pad));
        // One under the other with nothing between them: the ground was measured so.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 0.f));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + inner);
        if (words)
        {
            if (g_runs)
            {
                g_runs->text(begin, end, "", inner);
            }
            else
            {
                ImGui::TextUnformatted(begin, end);
            }
        }
        if (!files.empty())
        {
            ImGui::SetCursorScreenPos(ImVec2(at.x + pad, ImGui::GetCursorScreenPos().y));
            ImGui::PushStyleColor(ImGuiCol_Text, kDim);
            if (g_runs)
            {
                g_runs->text(files.data(), files.data() + files.size(), "", inner);
            }
            else
            {
                ImGui::TextUnformatted(files.data(), files.data() + files.size());
            }
            ImGui::PopStyleColor();
        }
        ImGui::PopTextWrapPos();
        ImGui::PopStyleVar();
        for (std::size_t shown = 0; shown < pictures.size(); ++shown)
        {
            const std::filesystem::path& file = item.attachedFiles[pictures[shown]];
            const ImVec2 corner(at.x + pad + static_cast<float>(shown % static_cast<std::size_t>(inRow)) * (kSquare + kBetween),
                                at.y + pad + picturesTop + static_cast<float>(shown / static_cast<std::size_t>(inRow)) * (kSquare + kBetween));
            const ImVec2 far(corner.x + kSquare, corner.y + kSquare);
            ImGui::SetCursorScreenPos(corner);
            ImGui::PushID(static_cast<int>(shown) + 4096);
            ImGui::InvisibleButton("##picture", ImVec2(kSquare, kSquare));
            const bool over = ImGui::IsItemHovered();
            ImGui::PopID();
            ImDrawList* list = ImGui::GetWindowDrawList();
            list->AddRectFilled(corner, far, IM_COL32(30, 34, 44, 255), 3.f);
            std::uint64_t texture = 0;
            int wide = 0;
            int tall = 0;
            const bool read = m_picture && m_picture(file, texture, wide, tall) && texture != 0 && wide > 0 && tall > 0;
            if (read)
            {
                // Whole, in the middle of its square.
                const float scale = std::min(kSquare / static_cast<float>(wide), kSquare / static_cast<float>(tall));
                const ImVec2 size(std::floor(static_cast<float>(wide) * scale), std::floor(static_cast<float>(tall) * scale));
                const ImVec2 from(std::floor(corner.x + (kSquare - size.x) * 0.5f), std::floor(corner.y + (kSquare - size.y) * 0.5f));
                list->AddImage(static_cast<ImTextureID>(texture), from, ImVec2(from.x + size.x, from.y + size.y), ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
            }
            else
            {
                list->AddRect(corner, far, IM_COL32(90, 96, 110, 255), 3.f);
            }
            if (over)
            {
                ImGui::BeginTooltip();
                if (read)
                {
                    const float larger = std::min(1.f, 320.f / static_cast<float>(std::max(wide, tall)));
                    ImGui::Image(
                        static_cast<ImTextureID>(texture), ImVec2(static_cast<float>(wide) * larger, static_cast<float>(tall) * larger),
                        ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
                }
                ImGui::TextUnformatted(file.u8string().c_str());
                ImGui::EndTooltip();
            }
        }
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + height + pad * 2.f));
        ImGui::Dummy(ImVec2(width, 0.f));
        break;
    }
    case Item::Kind::Agent:
        drawMarkdown(item.text);
        break;
    case Item::Kind::Thought:
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        if (ImGui::TreeNodeEx("Thinking", ImGuiTreeNodeFlags_SpanAvailWidth))
        {
            wrapped(item.text);
            ImGui::TreePop();
        }
        ImGui::PopStyleColor();
        break;
    case Item::Kind::Tool:
    {
        const AgentClient::Permission* asked = nullptr;
        for (const AgentClient::Permission& permission : m_client.permissions())
        {
            if (permission.toolId == item.id)
            {
                asked = &permission;
            }
        }
        // What the agent asks leave for is shown open: the user decides on what it says.
        if (asked)
        {
            ImGui::SetNextItemOpen(true, ImGuiCond_Always);
        }
        const std::string& title = item.title.empty() ? item.toolKind : item.title;
        ImGui::PushStyleColor(ImGuiCol_Text, statusColour(item.status));
        const bool unfolded = ImGui::TreeNodeEx(
            "tool", ImGuiTreeNodeFlags_SpanAvailWidth, "%s  [%s]", title.c_str(), statusWords(item.status));
        ImGui::PopStyleColor();
        if (unfolded)
        {
            for (const AgentClient::Location& location : item.locations)
            {
                // As text of the conversation: it is selected as any, and its file is opened from it.
                wrappedColored(kDim, location.line > 0 ? location.path + ":" + std::to_string(location.line) : location.path);
            }
            for (const AgentClient::ToolPart& part : item.parts)
            {
                if (part.kind == AgentClient::ToolPart::Kind::Diff)
                {
                    drawDiff(part);
                }
                else if (part.text.size() > kMostToolText)
                {
                    ImGui::PushStyleColor(ImGuiCol_Text, kDim);
                    wrapped(part.text.data(), part.text.data() + kMostToolText);
                    ImGui::PopStyleColor();
                    ImGui::TextColored(
                        kDim, "... %d more letters", static_cast<int>(part.text.size() - kMostToolText));
                }
                else
                {
                    wrappedColored(kDim, part.text);
                }
            }
            if (!item.input.empty() && ImGui::TreeNodeEx("Arguments", ImGuiTreeNodeFlags_SpanAvailWidth))
            {
                wrappedColored(kDim, item.input);
                ImGui::TreePop();
            }
            ImGui::TreePop();
        }
        if (asked)
        {
            drawPermission(*asked);
        }
        break;
    }
    case Item::Kind::Plan:
        for (const AgentClient::PlanEntry& entry : item.plan)
        {
            const bool done = entry.status == "completed";
            const bool now = entry.status == "in_progress";
            wrappedColored(done ? kGood : (now ? kBright : kDim), (done ? "[x] " : (now ? "[>] " : "[ ] ")) + entry.text);
        }
        break;
    case Item::Kind::Notice:
        if (!item.title.empty())
        {
            wrappedColored(statusColour(item.status), item.title);
        }
        if (!item.text.empty())
        {
            wrappedColored(kDim, item.text);
        }
        break;
    }
}

void AgentPanel::drawConversation()
{
    const std::vector<Item>& items = m_client.items();
    const float width = ImGui::GetContentRegionAvail().x;
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    if (m_shown.size() > items.size())
    {
        m_shown.clear();
    }
    m_shown.resize(items.size());
    for (std::size_t index = 0; index < items.size(); ++index)
    {
        const Item& item = items[index];
        Shown& shown = m_shown[index];
        std::size_t signature = signatureOf(item);
        if (item.kind == Item::Kind::Tool)
        {
            for (const AgentClient::Permission& permission : m_client.permissions())
            {
                if (permission.toolId == item.id)
                {
                    signature += 7919u * static_cast<std::size_t>(permission.key);
                }
            }
        }
        // What is off the window and has not changed keeps its place without being laid out.
        // But for what a Copy is about to take: its text is only there while it is drawn.
        const bool known = shown.height > 0.f && shown.signature == signature && shown.width == width;
        const int at = static_cast<int>(index);
        const bool copied = m_copyNow && at >= std::min(m_selectFrom.item, m_selectTo.item) && at <= std::max(m_selectFrom.item, m_selectTo.item);
        if (known && !copied && !ImGui::IsRectVisible(ImVec2(width, shown.height)))
        {
            ImGui::Dummy(ImVec2(width, shown.height));
            continue;
        }
        const float top = ImGui::GetCursorPosY();
        ImGui::PushID(at);
        if (g_runs)
        {
            g_runs->begin(at);
        }
        ImGui::BeginGroup();
        drawItem(item, index, width);
        ImGui::EndGroup();
        const std::string& whole = item.text.empty() ? item.title : item.text;
        if (!whole.empty() && ImGui::BeginPopupContextItem("copy"))
        {
            if (!(m_selectFrom == m_selectTo) && ImGui::MenuItem("Copy what is selected"))
            {
                // Taken by the next frame: of this one, the pieces off the window are passed already.
                m_copyAsked = true;
            }
            if (ImGui::MenuItem("Copy"))
            {
                ImGui::SetClipboardText(whole.c_str());
            }
            ImGui::EndPopup();
        }
        ImGui::PopID();
        ImGui::Dummy(ImVec2(width, 3.f));
        shown.signature = signature;
        shown.width = width;
        shown.height = std::max(ImGui::GetCursorPosY() - top - spacing, 1.f);
    }
    // A question about a tool the conversation does not show.
    for (const AgentClient::Permission& permission : m_client.permissions())
    {
        const bool shownWithTool = std::any_of(items.begin(), items.end(), [&](const Item& item) {
            return item.kind == Item::Kind::Tool && item.id == permission.toolId;
        });
        if (!shownWithTool)
        {
            drawPermission(permission);
            break;
        }
    }
    if (m_client.state() == State::Working)
    {
        const int dots = static_cast<int>(ImGui::GetTime() * 2.0) % 4;
        ImGui::TextColored(kDim, "Working%.*s", dots, "...");
    }
}

std::vector<const AgentClient::Command*> AgentPanel::commandHints() const
{
    std::vector<const AgentClient::Command*> hints;
    if (m_input.empty() || m_input[0] != '/' || m_input.find_first_of(" \n") != std::string::npos)
    {
        return hints;
    }
    for (const AgentClient::Command& command : m_client.commands())
    {
        if (hints.size() < 6 && command.name.compare(0, m_input.size() - 1, m_input, 1, std::string::npos) == 0)
        {
            hints.push_back(&command);
        }
    }
    return hints;
}

void AgentPanel::drawInput(const AgentPanelContext& context)
{
    const State state = m_client.state();
    const ImGuiStyle& style = ImGui::GetStyle();
    const float inputHeight = ImGui::GetTextLineHeight() * 3.f + kInputPadding.y * 2.f;
    const float buttonWidth = 62.f;

    // The agent's commands that begin as what is being written does: a line each, so that
    // the height kept for them (draw) holds.
    for (const AgentClient::Command* command : commandHints())
    {
        const std::string line = "/" + command->name + "  " + command->description;
        const std::size_t end = std::min(line.find('\n'), line.size());
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::TextUnformatted(line.data(), line.data() + end);
        ImGui::PopStyleColor();
    }

    // The messages that wait for the turn to end, the first to go first: a line each, with
    // a cross that takes it out.
    std::size_t taken = m_queue.size();
    for (std::size_t index = 0; index < std::min(m_queue.size(), kQueueLines); ++index)
    {
        const Queued& queued = m_queue[index];
        ImGui::PushID(static_cast<int>(index));
        if (ImGui::SmallButton("x##queued"))
        {
            taken = index;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Takes this message out of the queue.");
        }
        ImGui::SameLine();
        std::string line = "Queued: " + queued.words.substr(0, std::min(queued.words.find('\n'), queued.words.size()));
        if (!queued.files.empty())
        {
            line += "  [" + std::to_string(queued.files.size()) + (queued.files.size() == 1 ? " file]" : " files]");
        }
        ImGui::PushStyleColor(ImGuiCol_Text, kDim);
        ImGui::TextUnformatted(line.c_str());
        ImGui::PopStyleColor();
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Goes to the agent when it ends its turn:\n%.600s", queued.words.c_str());
        }
        ImGui::PopID();
    }
    if (m_queue.size() > kQueueLines)
    {
        ImGui::TextColored(kDim, "... and %d more in the queue", static_cast<int>(m_queue.size() - kQueueLines));
    }
    if (taken < m_queue.size())
    {
        m_queue.erase(m_queue.begin() + static_cast<std::ptrdiff_t>(taken));
    }
    // The files that go with the message that is being written, on one line.
    if (!m_attached.empty())
    {
        std::size_t removed = m_attached.size();
        for (std::size_t index = 0; index < m_attached.size(); ++index)
        {
            const AgentClient::Attachment& file = m_attached[index];
            ImGui::PushID(static_cast<int>(index));
            if (index > 0)
            {
                ImGui::SameLine();
            }
            if (ImGui::SmallButton("x##file"))
            {
                removed = index;
            }
            ImGui::SameLine(0.f, style.ItemInnerSpacing.x);
            ImGui::TextUnformatted(file.file.filename().u8string().c_str());
            if (ImGui::IsItemHovered())
            {
                const bool picture = !AgentClient::imageType(file.file).empty();
                std::error_code sizeError;
                const std::uintmax_t bytes = picture ? std::filesystem::file_size(file.file, sizeError) : 0;
                const bool fits = picture && !sizeError && bytes <= AgentClient::kMostImageBytes;
                const State now = m_client.state();
                const bool known = now == State::Ready || now == State::Working;
                ImGui::BeginTooltip();
                // The picture itself, no larger than a hint should be.
                std::uint64_t texture = 0;
                int wide = 0;
                int tall = 0;
                if (picture && context.picture && context.picture(file.file, texture, wide, tall) && texture != 0 && wide > 0 && tall > 0)
                {
                    const float scale = std::min(1.f, 240.f / static_cast<float>(std::max(wide, tall)));
                    ImGui::Image(
                        static_cast<ImTextureID>(texture), ImVec2(static_cast<float>(wide) * scale, static_cast<float>(tall) * scale),
                        ImVec2(0.f, 0.f), ImVec2(1.f, 1.f));
                }
                ImGui::TextUnformatted(file.file.u8string().c_str());
                ImGui::TextUnformatted(agentFileHint(picture, fits, known, m_client.takesImages()));
                ImGui::EndTooltip();
            }
            ImGui::PopID();
        }
        if (removed < m_attached.size())
        {
            m_attached.erase(m_attached.begin() + static_cast<std::ptrdiff_t>(removed));
        }
    }
    if (!m_attachNote.empty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, kWarn);
        ImGui::TextUnformatted(m_attachNote.c_str());
        ImGui::PopStyleColor();
    }

    // The field and the buttons beside it, with round corners.
    ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, kInputRounding);
    float beside = buttonWidth + style.ItemSpacing.x;
    if (context.pickFile)
    {
        if (ImGui::Button("+##attach", ImVec2(ImGui::GetFrameHeight() + 8.f, inputHeight)))
        {
            std::filesystem::path file;
            if (context.pickFile(file))
            {
                attach(file);
            }
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Sends a picture or another file with the message. A file can also be let go of over this window.");
        }
        ImGui::SameLine();
    }
    if (m_focusInput)
    {
        ImGui::SetKeyboardFocusHere();
        m_focusInput = false;
    }
    // A picture pasted: the field takes a text the clipboard holds by itself, and with no
    // text there the picture it may hold goes with the message as a file.
    if (context.pastePicture && m_inputActive && ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_V))
    {
        const char* text = ImGui::GetClipboardText();
        std::filesystem::path file;
        if ((!text || text[0] == '\0') && context.pastePicture(file))
        {
            attach(file);
        }
    }
    // Enter sends. With Ctrl, Shift or the system's own key (Cmd, or Ctrl on a Mac, where
    // the interface has the two the other way round) it begins a new line: the field
    // knows the first of them, so the others are shown to it as that one while it reads
    // the key.
    ImGuiIO& io = ImGui::GetIO();
    const bool enterKey = ImGui::IsKeyPressed(ImGuiKey_Enter, true) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter, true);
    const bool wasControl = io.KeyCtrl;
    if (enterKey && (io.KeyShift || io.KeySuper))
    {
        io.KeyCtrl = true;
    }
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, kInputPadding);
    ImGui::PushID(m_inputEpoch);
    const bool entered = inputLines(
        "##prompt", m_input, ImVec2(-beside, inputHeight), ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine);
    m_inputActive = ImGui::IsItemActive();
    ImGui::PopID();
    ImGui::PopStyleVar();
    io.KeyCtrl = wasControl;
    if (ImGui::IsItemHovered() && m_input.empty())
    {
        ImGui::SetTooltip("Enter sends. Shift+Enter or Ctrl+Enter begins a new line.");
    }
    ImGui::SameLine();
    const bool nothing = (blank(m_input) && m_attached.empty()) || m_settings.current() == nullptr;
    bool send = false;
    if (state == State::Working)
    {
        // The agent is answering: what is written goes to the queue, and Stop is beside it.
        const float half = (inputHeight - style.ItemSpacing.y) * 0.5f;
        ImGui::BeginGroup();
        ImGui::BeginDisabled(nothing);
        send = ImGui::Button("Queue", ImVec2(buttonWidth, half));
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        {
            ImGui::SetTooltip("The agent is answering. The message waits, and goes when it ends its turn. Enter does the same.");
        }
        if (ImGui::Button("Stop", ImVec2(buttonWidth, half)))
        {
            m_client.cancel();
            // What comes next is written: the keys are the field's again.
            m_focusInput = true;
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip(
                m_queue.empty() ? "Asks the agent to stop what it is doing. The agent stays."
                                : "Asks the agent to stop what it is doing. The agent stays, and the next message of the queue goes to it.");
        }
        ImGui::EndGroup();
    }
    else
    {
        ImGui::BeginDisabled(nothing);
        send = ImGui::Button("Send", ImVec2(buttonWidth, inputHeight));
        ImGui::EndDisabled();
    }
    ImGui::PopStyleVar();
    send = (send || entered) && !nothing;
    if (entered && nothing)
    {
        m_focusInput = true;
    }
    if (send)
    {
        const std::string words = std::move(m_input);
        const std::vector<AgentClient::Attachment> files = std::move(m_attached);
        m_input.clear();
        m_attached.clear();
        submit(context, words, files);
        m_focusInput = true;
    }

    ImGui::Checkbox("Tell it what is selected", &m_tellSelection);
    if (ImGui::IsItemHovered())
    {
        if (context.selection.empty())
        {
            ImGui::SetTooltip("With a message, the agent is told what is selected in the editor. Nothing is now.");
        }
        else
        {
            ImGui::SetTooltip("With a message, the agent is told:\n%s", context.selection.c_str());
        }
    }
    if (m_client.contextTokens() > 0)
    {
        char used[64];
        std::snprintf(
            used, sizeof(used), "%lldk of %lldk tokens", m_client.usedTokens() / 1000, m_client.contextTokens() / 1000);
        ImGui::SameLine(std::max(ImGui::GetContentRegionAvail().x - ImGui::CalcTextSize(used).x, 0.f) +
                        ImGui::GetCursorPosX());
        ImGui::TextColored(kDim, "%s", used);
    }
}

void AgentPanel::pickForEdit(const std::string& name)
{
    m_editing = name;
    const AgentProfile* agent = m_settings.find(name);
    m_editName = agent ? agent->name : std::string();
    m_editCommand = agent ? agent->command : std::string();
    m_editArguments = agent ? joinArguments(agent->arguments) : std::string();
    m_editEnvironment = agent ? joinEnvironment(agent->environment) : std::string();
    m_foundFor.clear();
    m_found.clear();
}

void AgentPanel::drawSettingsWindow(const AgentPanelContext& context)
{
    if (!m_settingsOpen)
    {
        m_settingsShown = false;
        return;
    }
    if (!m_settingsShown)
    {
        // Opened: the agents as the file has them now, which another editor may have written.
        m_settingsShown = true;
        refreshSettings();
    }
    ImGui::SetNextWindowSize(ImVec2(680.f, 420.f), ImGuiCond_FirstUseEver);
    if (!ImGui::Begin("Agents", &m_settingsOpen, ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoCollapse))
    {
        ImGui::End();
        return;
    }
    if (!m_settings.find(m_editing))
    {
        pickForEdit(m_settings.agents.empty() ? std::string() : m_settings.agents.front().name);
    }
    wrappedColored(
        kDim,
        "The agents you work with. The editor starts the chosen one in the project's folder and talks to it over the "
        "Agent Client Protocol. They are kept for you on this computer, not in the project.");

    bool changed = false;
    const float listWidth = 190.f;
    if (ImGui::BeginChild("list", ImVec2(listWidth, -ImGui::GetFrameHeightWithSpacing()), ImGuiChildFlags_Borders))
    {
        std::string picked;
        for (const AgentProfile& agent : m_settings.agents)
        {
            if (ImGui::Selectable(agent.name.c_str(), agent.name == m_editing))
            {
                picked = agent.name;
            }
        }
        if (!picked.empty())
        {
            pickForEdit(picked);
        }
    }
    ImGui::EndChild();
    ImGui::SameLine();
    if (ImGui::BeginChild("fields", ImVec2(0.f, -ImGui::GetFrameHeightWithSpacing())))
    {
        AgentProfile* agent = m_settings.find(m_editing);
        if (!agent)
        {
            wrappedColored(kDim, "Add an agent to begin: one of those the editor knows how to start, or an empty one.");
        }
        else
        {
            ImGui::PushItemWidth(-110.f);
            inputText("Name", m_editName);
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                // A name is what the agent is found by: it stays its own, is not left empty,
                // and is kept as the file gives it back, without the blanks round it.
                const std::string before = agent->name;
                m_editName = m_settings.rename(before, m_editName);
                m_editing = m_editName;
                changed = changed || m_editName != before;
            }
            inputText("Command", m_editCommand);
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                m_editCommand = trimmedAgentText(m_editCommand);
                changed = changed || agent->command != m_editCommand;
                agent->command = m_editCommand;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("The agent's program: its path, or its name when its folder is in PATH.");
            }
            inputText("Arguments", m_editArguments);
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                agent->arguments = splitArguments(m_editArguments);
                m_editArguments = joinArguments(agent->arguments);
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("With blanks between them. One with a blank in it goes between double quotes.");
            }
            inputLines("Environment", m_editEnvironment, ImVec2(0.f, ImGui::GetTextLineHeight() * 4.5f));
            if (ImGui::IsItemDeactivatedAfterEdit())
            {
                agent->environment = splitEnvironment(m_editEnvironment);
                m_editEnvironment = joinEnvironment(agent->environment);
                changed = true;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("Variables for the program, one NAME=value a line, over the editor's own.");
            }
            ImGui::PopItemWidth();

            // Where the command is, asked of the disk only when what is written changes.
            std::string pathList;
            for (const auto& [name, value] : agent->environment)
            {
                if (name == "PATH" || name == "Path")
                {
                    pathList = value;
                }
            }
            const std::string key = agent->command + "\n" + pathList;
            if (key != m_foundFor)
            {
                m_foundFor = key;
                m_found = AgentProcess::findProgram(agent->command, context.project, pathList).u8string();
            }
            if (blank(agent->command))
            {
                wrappedColored(kWarn, "An agent needs a command.");
            }
            else if (m_found.empty())
            {
                wrappedColored(kWarn, "\"" + agent->command + "\" is not found. Install the agent, or give the path of its program.");
            }
            else
            {
                wrappedColored(kDim, "Found: " + m_found);
            }
            wrappedColored(
                kDim,
                "Sign in with the agent's own program before the first use. The agent works with your account and "
                "asks here before it changes a file or runs a command, unless you told it otherwise.");
        }
    }
    ImGui::EndChild();

    if (ImGui::Button("Add"))
    {
        ImGui::OpenPopup("add agent");
    }
    if (ImGui::BeginPopup("add agent"))
    {
        const AgentProfile* added = nullptr;
        for (const AgentProfile& known : knownAgents())
        {
            if (ImGui::MenuItem(known.name.c_str()))
            {
                added = &known;
            }
            if (ImGui::IsItemHovered())
            {
                ImGui::SetTooltip("%s %s", known.command.c_str(), joinArguments(known.arguments).c_str());
            }
        }
        ImGui::Separator();
        const bool empty = ImGui::MenuItem("Another agent...");
        if (added || empty)
        {
            AgentProfile agent = added ? *added : AgentProfile();
            agent.name = m_settings.freeName(added ? added->name : "Agent");
            m_settings.agents.push_back(agent);
            if (m_settings.agents.size() == 1)
            {
                m_settings.chosen = agent.name;
            }
            pickForEdit(agent.name);
            changed = true;
        }
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(m_settings.find(m_editing) == nullptr);
    if (ImGui::Button("Remove"))
    {
        const std::string removed = m_editing;
        m_settings.agents.erase(
            std::remove_if(
                m_settings.agents.begin(), m_settings.agents.end(),
                [&](const AgentProfile& agent) { return agent.name == removed; }),
            m_settings.agents.end());
        if (m_settings.chosen == removed)
        {
            m_settings.chosen = m_settings.agents.empty() ? std::string() : m_settings.agents.front().name;
        }
        pickForEdit(m_settings.agents.empty() ? std::string() : m_settings.agents.front().name);
        changed = true;
    }
    ImGui::EndDisabled();
    ImGui::End();
    if (changed)
    {
        storeSettings();
    }
}
