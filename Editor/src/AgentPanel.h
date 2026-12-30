#pragma once

#include "AgentClient.h"
#include "AgentSettings.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

struct ImFont;

// What the editor tells the panel each frame.
struct AgentPanelContext
{
    // The folder the agent works in.
    std::filesystem::path project;
    // The editor's version, as the agent is told it.
    std::string editorVersion;
    // What is selected in the editor, in a line the agent is told with a prompt. Empty: nothing.
    std::string selection;
    // A font with more signs than the interface's own, for what is written in the conversation.
    // May be null.
    ImFont* textFont = nullptr;
    // Asked when an agent is started: the MCP servers its session is given, and in note why
    // the editor's own is not among them, to tell the user. May be empty.
    std::function<std::vector<AgentClient::McpServer>(std::string& note)> mcpServers;
    // The files the user let go of over the editor's window since the last frame, and where,
    // in the interface's own coordinates. The panel takes those let go of over its window.
    std::vector<std::filesystem::path> droppedFiles;
    float dropX = 0.f;
    float dropY = 0.f;
    // Asks the user for a file to send with a message, with the system's own dialog. False
    // when none was chosen. May be empty: the panel then has no button for it.
    std::function<bool(std::filesystem::path& file)> pickFile;
    // Opens a file or a folder that the conversation names. May be empty: a name is then
    // no more than text.
    std::function<void(const std::filesystem::path& path)> openPath;
    // A picture's file as something the interface draws: its texture and its size in
    // pixels, the first row at the top. False when it is none, or is not read yet. May be
    // empty: a picture that goes with a message is then shown by its name alone.
    std::function<bool(const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height)> picture;
    // Writes the picture the system's clipboard holds to a file of its own choosing and
    // gives the file. False when the clipboard holds no picture. May be empty.
    std::function<bool(std::filesystem::path& file)> pastePicture;
};

// The file or the folder a word of the conversation names, or nothing when it names none
// that is there. The word is as it stands between two blanks: the marks round it go (quotes,
// brackets, a full stop after it), so does a line after a colon or a '#' ("a.cpp:42",
// "a.cpp#L42"), and of a Markdown link it is what is between its round brackets. A name
// that does not begin at a disk's root is looked for from the project's folder.
std::filesystem::path agentPathNamed(const std::string& word, const std::filesystem::path& project);

// A paragraph of the agent's without the marks of bold ("**"), which the conversation does
// not draw. Only the marks that are a pair go, one with a letter after it and the next with
// a letter before it: not those in a span of code, nor those beside a slash, where two stars
// are a part of a name ("src/**/*.cpp"). False, with `out` left alone, when there is none.
bool agentBoldMarksOut(const char* begin, const char* end, std::string& out);

// What the panel says of a file that goes with a message: how the agent is given it.
// picture: the file is a picture by its name; fits: it is no larger than a picture given
// whole may be; known: an agent runs with its session open, so what it takes is known;
// takes: that agent takes pictures.
const char* agentFileHint(bool picture, bool fits, bool known, bool takes);

// The editor's window for working with a coding agent: which agent, the conversation, what
// the agent asks leave for, and what the user writes to it. A second window, "Agents", is
// where the user says which agents there are and how each is started.
class AgentPanel
{
public:
    // The user's agents, read once and written when they change. Without these the list
    // lasts as long as the editor does.
    std::function<AgentSettings()> load;
    std::function<void(const AgentSettings&)> save;
    // What the panel keeps beside them: whether it was shown, and the last conversation of
    // each agent in each project. Without these, nothing of it lasts.
    std::function<AgentPanelKept()> loadKept;
    std::function<void(const AgentPanelKept&)> saveKept;

    // Whether the window is shown. The agent goes on working while it is not.
    bool open = false;

    // Once a frame, between ImGui::NewFrame and ImGui::Render, shown or not.
    void draw(const AgentPanelContext& context);
    // Shows the "Agents" window.
    void openSettings();
    // Ends the agent. Before the interface is taken down.
    void shutdown();

    // For the editor and for tests.
    AgentClient& client() { return m_client; }
    AgentSettings& settings();
    // Sends the text as the user would with the Send button, and the files with it: starts
    // the agent first when none runs, and while the agent answers it is put in the queue,
    // to go when the turn ends.
    void submit(const AgentPanelContext& context, const std::string& words, const std::vector<AgentClient::Attachment>& files = {});
    // The messages that wait for the agent to end its turn, in the order they go.
    std::size_t queued() const { return m_queue.size(); }
    // The files that go with the next message.
    const std::vector<AgentClient::Attachment>& attached() const { return m_attached; }
    // What of the conversation's text is selected, as a Copy gives it. Empty: nothing, or
    // nothing of it is on the window (a Copy still takes it: it draws what it takes).
    const std::string& selectedText() const { return m_selectedText; }
    // Whether Ctrl+C is the conversation's in this frame: it has the keys and something of
    // it is selected. The editor's own Copy leaves the key alone then.
    bool wantsCopyKey() const { return m_wantsCopyKey; }
    // What is written in the field and not sent yet.
    const std::string& written() const { return m_input; }
    // The conversation kept for the chosen agent in that project, to go on with; null: none.
    const AgentKeptSession* keptSession(const AgentPanelContext& context);
    // All those kept for the chosen agent in that project, the last one first.
    std::vector<AgentKeptSession> keptSessions(const AgentPanelContext& context);

    // A place in the conversation's text: which piece of the conversation, which run of
    // text of it as it is drawn, and how many bytes into that run.
    struct TextSpot
    {
        int item = -1;
        int run = 0;
        int offset = 0;
        bool operator==(const TextSpot& other) const { return item == other.item && run == other.run && offset == other.offset; }
        bool operator<(const TextSpot& other) const
        {
            return item != other.item ? item < other.item : (run != other.run ? run < other.run : offset < other.offset);
        }
    };

private:
    struct Shown
    {
        std::size_t signature = 0;
        float width = 0.f;
        float height = 0.f;
    };
    // A message that waits its turn.
    struct Queued
    {
        std::string words;
        std::vector<AgentClient::Attachment> files;
    };

    // resume: the id of a session of the agent's to go on with.
    bool start(const AgentPanelContext& context, const std::string& resume = {});
    // Reads what is kept, once; writes a change to it over what the file has now, which
    // another editor that is open may have written.
    void readKept();
    void storeKept(const std::function<bool(AgentPanelKept&)>& change);
    void keepSession(const AgentPanelContext& context);
    void sendWaiting(const AgentPanelContext& context);
    void sendQueued(const AgentPanelContext& context);
    void takeDropped(const AgentPanelContext& context);
    void attach(const std::filesystem::path& file);
    // Puts a text in the field from outside it. A field that is being written in keeps
    // its own text, so the field is made anew, with the keys if it had them.
    void setWritten(std::string words);
    // How tall what is under the conversation is: the commands hinted at, the queue, the
    // files, the field and the line under it.
    float inputAreaHeight() const;
    void beginText(const AgentPanelContext& context);
    void endText(const AgentPanelContext& context);
    void drawHeader(const AgentPanelContext& context);
    void drawOptions();
    void drawState(const AgentPanelContext& context);
    void drawConversation();
    void drawItem(const AgentClient::Item& item, std::size_t index, float width);
    void drawPermission(const AgentClient::Permission& permission);
    void drawInput(const AgentPanelContext& context);
    void drawSettingsWindow(const AgentPanelContext& context);
    void pickForEdit(const std::string& name);
    // Writes the agents, and reads them: over what another editor that is open may have
    // written to the file since (mergeAgentSettings).
    void storeSettings();
    void refreshSettings();
    // The agent's commands that begin as what is being written does, six at most: the lines
    // shown over the input.
    std::vector<const AgentClient::Command*> commandHints() const;

    AgentClient m_client;
    AgentSettings m_settings;
    // The agents as the file had them when it was last read or written here.
    AgentSettings m_synced;
    bool m_settingsRead = false;
    // The agent that runs, which may no longer be the chosen one.
    std::string m_runningName;
    // Why the last start did not happen, and what the session is without.
    std::string m_startError;
    std::string m_mcpNote;
    std::chrono::steady_clock::time_point m_startedAt;
    // What the user wrote, and what waits for the agent to be ready.
    std::string m_input;
    std::string m_waiting;
    std::vector<AgentClient::Attachment> m_waitingFiles;
    // The files that go with what is being written, and the messages that wait for the
    // turn to end.
    std::vector<AgentClient::Attachment> m_attached;
    std::vector<Queued> m_queue;
    // Why a file was not taken, said under the field until the next one is.
    std::string m_attachNote;
    // Which field the field is (setWritten), and whether it had the keys in the last frame.
    int m_inputEpoch = 0;
    bool m_inputActive = false;
    // What is kept from one run to the next, and what of the session that is open was
    // last kept: the client's revision then.
    AgentPanelKept m_kept;
    bool m_keptRead = false;
    unsigned m_keptRevision = 0;
    // The selection of the conversation's text: from where the button went down to where
    // the pointer is. The same place twice: nothing.
    TextSpot m_selectFrom;
    TextSpot m_selectTo;
    bool m_selecting = false;
    // A Copy is asked for (the key, the menu) in one frame and taken in the next, which
    // draws all of what is selected for it.
    bool m_copyAsked = false;
    bool m_copyNow = false;
    bool m_wantsCopyKey = false;
    // The agent was started to go on with a conversation: whether it did is known when it
    // is ready.
    bool m_resumeAsked = false;
    std::string m_selectedText;
    bool m_tellSelection = true;
    // The editor's way to a picture's texture, as the frame being drawn was given it.
    std::function<bool(const std::filesystem::path& file, std::uint64_t& texture, int& width, int& height)> m_picture;
    bool m_focusInput = false;
    // The conversation as it was last drawn: what is off the window is not laid out again.
    std::vector<Shown> m_shown;
    // Frames for which the conversation is brought to its end wherever the user had it.
    int m_forceEnd = 0;
    AgentClient::State m_shownState = AgentClient::State::Stopped;

    // The "Agents" window, and whether it was drawn in the last frame.
    bool m_settingsOpen = false;
    bool m_settingsShown = false;
    std::string m_editing;
    std::string m_editName;
    std::string m_editCommand;
    std::string m_editArguments;
    std::string m_editEnvironment;
    std::string m_foundFor;
    std::string m_found;
};
