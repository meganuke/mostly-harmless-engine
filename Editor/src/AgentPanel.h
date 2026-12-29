#pragma once

#include "AgentClient.h"
#include "AgentSettings.h"

#include <chrono>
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
};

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
    // Sends the text as the user would with the Send button: starts the agent first when
    // none runs.
    void submit(const AgentPanelContext& context, const std::string& words);

private:
    struct Shown
    {
        std::size_t signature = 0;
        float width = 0.f;
        float height = 0.f;
    };

    bool start(const AgentPanelContext& context);
    void sendWaiting(const AgentPanelContext& context);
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
    bool m_tellSelection = true;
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
