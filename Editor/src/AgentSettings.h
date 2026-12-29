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
};

// Agents that speak the protocol, each with the command its makers give to start it that way.
// They are a place to start from: the user's copy can be changed, and a command changes with
// the agent's versions.
const std::vector<AgentProfile>& knownAgents();

// The settings as they are written to a file and read back. Reading takes what is well
// formed and leaves the rest out: an agent with no name or no command, a second agent of a
// name, a value of another kind.
nlohmann::json agentSettingsToJson(const AgentSettings& settings);
AgentSettings agentSettingsFromJson(const nlohmann::json& stored);

// Arguments as one line of text and back. An argument with a blank or a quote in it is
// written between double quotes, with a backslash before each quote and backslash inside.
std::string joinArguments(const std::vector<std::string>& arguments);
std::vector<std::string> splitArguments(const std::string& line);

// Variables as text, one "NAME=value" a line, and back. A line with no name is left out.
std::string joinEnvironment(const std::vector<std::pair<std::string, std::string>>& environment);
std::vector<std::pair<std::string, std::string>> splitEnvironment(const std::string& text);
