#pragma once

#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

// Which coding agents the user of this machine works with, and how each is started. Kept for
// the user outside every project: a project does not say which agent its author uses.

// One agent: the program the editor starts to talk to it over the Agent Client Protocol.
struct AgentProfile
{
    // What the panel shows it as. No two have the same name.
    std::string name;
    // The program: a path, or a name looked for in PATH.
    std::string command;
    std::vector<std::string> arguments;
    // Variables set for the program over the editor's own.
    std::vector<std::pair<std::string, std::string>> environment;
};

struct AgentSettings
{
    std::vector<AgentProfile> agents;
    // The name of the agent the panel starts. Empty, or a name that is gone: the first.
    std::string chosen;

    // The chosen agent, or the first; nullptr when there is none.
    const AgentProfile* current() const;
    AgentProfile* find(const std::string& name);
    // A name no agent of the list has yet: wanted, or wanted with a number after it.
    std::string freeName(const std::string& wanted) const;
    // Gives the agent of that name another: `wanted` without the blanks round it, as a name
    // is read back from the file. Nothing changes when that is empty or is another agent's.
    // The chosen agent stays the chosen one. Returns the name the agent has after the call.
    std::string rename(const std::string& name, const std::string& wanted);
};

// A text of the settings without the blanks round it: how a name and a command are read back.
std::string trimmedAgentText(const std::string& text);
bool sameAgent(const AgentProfile& a, const AgentProfile& b);

// The settings to write when the file may have been written since they were read, by another
// editor that is open: `base` is the list as this editor last read or wrote it, `mine` as it
// is here now and `theirs` as the file has it now. An agent the other added is kept, one it
// took out goes unless it was changed here, and of one that both have the copy changed here
// wins. What was added, changed or taken out here stays so. The chosen agent is this
// editor's, when it is still there.
AgentSettings mergeAgentSettings(const AgentSettings& base, const AgentSettings& mine, const AgentSettings& theirs);

// Agents that speak the protocol, each with the command its makers give to start it that way.
// They are a place to start from: the user's copy can be changed, and a command changes with
// the agent's versions.
const std::vector<AgentProfile>& knownAgents();

// The settings as they are written to a file and read back. Reading takes what is well
// formed and leaves the rest out: an agent with no name or no command, a second agent of a
// name, a value of another kind.
nlohmann::json agentSettingsToJson(const AgentSettings& settings);
AgentSettings agentSettingsFromJson(const nlohmann::json& stored);

// What the agent panel keeps from one run of the editor to the next beside the agents:
// whether it was shown, and the conversations with each agent in each project, for the
// user to go on with one of them.
struct AgentKeptSession
{
    // The project's folder and the agent's name: the conversations are kept for the two.
    std::string project;
    std::string agent;
    // The agent's id of the session (AgentClient::sessionId), and the user's first words
    // in it, to know it by.
    std::string sessionId;
    std::string title;
    // When it was last kept, in seconds since 1970. 0: not known.
    long long when = 0;
};

struct AgentPanelKept
{
    bool open = false;
    // The last one kept is the last of the list. No more than kMostEach for an agent in a
    // project, nor than kMost in all: the oldest go.
    std::vector<AgentKeptSession> sessions;
    static constexpr std::size_t kMost = 200;
    static constexpr std::size_t kMostEach = 20;

    // The last conversation kept for an agent in a project. Null: none.
    const AgentKeptSession* find(const std::string& project, const std::string& agent) const;
    // Those kept for an agent in a project, the last one first.
    std::vector<AgentKeptSession> of(const std::string& project, const std::string& agent) const;
    // Keeps a conversation as the last of its agent in its project, in the place of the
    // one of its id when that is kept already. False when it was so already.
    bool keep(const AgentKeptSession& session);
    // Takes one out, by its id.
    bool forget(const std::string& project, const std::string& agent, const std::string& sessionId);
};

// As it is written to a file and read back. Reading takes what is well formed.
nlohmann::json agentPanelKeptToJson(const AgentPanelKept& kept);
AgentPanelKept agentPanelKeptFromJson(const nlohmann::json& stored);

// Arguments as one line of text and back. An argument with a blank or a quote in it is
// written between double quotes, with a backslash before each quote and backslash inside.
std::string joinArguments(const std::vector<std::string>& arguments);
std::vector<std::string> splitArguments(const std::string& line);

// Variables as text, one "NAME=value" a line, and back. A line with no name is left out.
std::string joinEnvironment(const std::vector<std::pair<std::string, std::string>>& environment);
std::vector<std::pair<std::string, std::string>> splitEnvironment(const std::string& text);
