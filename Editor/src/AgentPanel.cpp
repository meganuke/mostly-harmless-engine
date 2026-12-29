#include "AgentPanel.h"

#include <imgui.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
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

void wrapped(const char* begin, const char* end)
{
    ImGui::PushTextWrapPos(0.f);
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
    if (!longLine)
    {
        ImGui::TextUnformatted(begin, end);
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
        ImGui::TextUnformatted(at, shownEnd);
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
            continue;
        }
        if (code)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, kCode);
            if (begin == end)
            {
                ImGui::TextUnformatted(" ");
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
                ImGui::PushStyleColor(ImGuiCol_Text, kBright);
                wrapped(words + 1, end);
                ImGui::PopStyleColor();
                continue;
            }
        }
        const bool bullet = end - first >= 2 && (*first == '-' || *first == '*' || *first == '+') && first[1] == ' ';
        const char* words = bullet ? first + 2 : first;
        const char* shownBegin = words;
        const char* shownEnd = end;
        static const char kBold[] = "**";
        if (std::search(words, end, kBold, kBold + 2) != end)
        {
            plain.assign(words, end);
            for (std::size_t mark = plain.find(kBold); mark != std::string::npos; mark = plain.find(kBold, mark))
            {
                plain.erase(mark, 2);
            }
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
            wrapped(shownBegin, shownEnd);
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
    std::size_t sum = item.text.size() * 31u + item.title.size() * 7u + item.input.size() + item.locations.size();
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

bool AgentPanel::start(const AgentPanelContext& context)
{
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

void AgentPanel::submit(const AgentPanelContext& context, const std::string& words)
{
    if (blank(words))
    {
        return;
    }
    switch (m_client.state())
    {
    case State::Ready:
    {
        std::string error;
        if (m_client.prompt(words, error, m_tellSelection ? context.selection : std::string()))
        {
            m_forceEnd = 3;
        }
        else
        {
            m_startError = error;
            m_input = words;
        }
        return;
    }
    case State::Stopped:
    case State::Failed:
        // The agent is started for the user, and the text goes to it when it is ready.
        if (start(context))
        {
            m_waiting = words;
        }
        else
        {
            m_input = words;
        }
        return;
    case State::Starting:
    case State::SignIn:
        m_waiting = m_waiting.empty() ? words : m_waiting + "\n\n" + words;
        return;
    case State::Working:
        m_input = words;
        return;
    }
}

void AgentPanel::sendWaiting(const AgentPanelContext& context)
{
    if (m_waiting.empty())
    {
        return;
    }
    const State state = m_client.state();
    if (state == State::Ready)
    {
        const std::string words = std::move(m_waiting);
        m_waiting.clear();
        submit(context, words);
    }
    else if (state == State::Failed || state == State::Stopped)
    {
        // Not sent: back where the user can send it again.
        m_input = m_input.empty() ? m_waiting : m_waiting + "\n\n" + m_input;
        m_waiting.clear();
    }
}

void AgentPanel::draw(const AgentPanelContext& context)
{
    settings();
    m_client.update();
    sendWaiting(context);
    drawSettingsWindow(context);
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
    drawHeader(context);
    drawOptions();

    // What is written and read is in the conversation's font, and so are the heights below.
    if (context.textFont)
    {
        ImGui::PushFont(context.textFont);
    }
    const ImGuiStyle& style = ImGui::GetStyle();
    const float inputHeight = ImGui::GetTextLineHeight() * 3.f + style.FramePadding.y * 2.f;
    // Under the conversation: the commands hinted at, the input and the line under it.
    const float below = inputHeight + ImGui::GetFrameHeightWithSpacing() + style.ItemSpacing.y * 2.f +
                        static_cast<float>(commandHints().size()) * ImGui::GetTextLineHeightWithSpacing();
    if (ImGui::BeginChild("conversation", ImVec2(0.f, -below), ImGuiChildFlags_Borders))
    {
        // What the agent's state asks of the user comes last, next to where they write.
        drawConversation();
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
        if (m_forceEnd > 0 || ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 2.f)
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
        const ImVec2 size = ImGui::CalcTextSize(begin, end, false, std::max(width - pad * 2.f, 40.f));
        ImGui::GetWindowDrawList()->AddRectFilled(
            at, ImVec2(at.x + width, at.y + size.y + pad * 2.f), IM_COL32(50, 56, 70, 255), 4.f);
        ImGui::SetCursorScreenPos(ImVec2(at.x + pad, at.y + pad));
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + std::max(width - pad * 2.f, 40.f));
        ImGui::TextUnformatted(begin, end);
        ImGui::PopTextWrapPos();
        ImGui::SetCursorScreenPos(ImVec2(at.x, at.y + size.y + pad * 2.f));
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
                if (location.line > 0)
                {
                    ImGui::TextColored(kDim, "%s:%d", location.path.c_str(), location.line);
                }
                else
                {
                    ImGui::TextColored(kDim, "%s", location.path.c_str());
                }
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
        const bool known = shown.height > 0.f && shown.signature == signature && shown.width == width;
        if (known && !ImGui::IsRectVisible(ImVec2(width, shown.height)))
        {
            ImGui::Dummy(ImVec2(width, shown.height));
            continue;
        }
        const float top = ImGui::GetCursorPosY();
        ImGui::PushID(static_cast<int>(index));
        ImGui::BeginGroup();
        drawItem(item, index, width);
        ImGui::EndGroup();
        const std::string& copied = item.text.empty() ? item.title : item.text;
        if (!copied.empty() && ImGui::BeginPopupContextItem("copy"))
        {
            if (ImGui::MenuItem("Copy"))
            {
                ImGui::SetClipboardText(copied.c_str());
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
    const float inputHeight = ImGui::GetTextLineHeight() * 3.f + style.FramePadding.y * 2.f;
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

    if (m_focusInput)
    {
        ImGui::SetKeyboardFocusHere();
        m_focusInput = false;
    }
    const bool entered = inputLines(
        "##prompt", m_input, ImVec2(-(buttonWidth + style.ItemSpacing.x), inputHeight),
        ImGuiInputTextFlags_EnterReturnsTrue | ImGuiInputTextFlags_CtrlEnterForNewLine);
    if (ImGui::IsItemHovered() && m_input.empty())
    {
        ImGui::SetTooltip("Enter sends. Ctrl+Enter begins a new line.");
    }
    ImGui::SameLine();
    bool send = false;
    if (state == State::Working)
    {
        if (ImGui::Button("Stop", ImVec2(buttonWidth, inputHeight)))
        {
            m_client.cancel();
        }
        if (ImGui::IsItemHovered())
        {
            ImGui::SetTooltip("Asks the agent to stop what it is doing. The agent stays.");
        }
        // Enter keeps the field: what is written waits for the turn to end.
        if (entered)
        {
            m_focusInput = true;
        }
    }
    else
    {
        const bool nothing = blank(m_input) || m_settings.current() == nullptr;
        ImGui::BeginDisabled(nothing);
        send = ImGui::Button("Send", ImVec2(buttonWidth, inputHeight));
        ImGui::EndDisabled();
        send = (send || entered) && !nothing;
        if (entered && nothing)
        {
            m_focusInput = true;
        }
    }
    if (send)
    {
        const std::string words = std::move(m_input);
        m_input.clear();
        submit(context, words);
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
