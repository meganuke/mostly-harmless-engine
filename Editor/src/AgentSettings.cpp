#include "AgentSettings.h"

#include <algorithm>

namespace
{
using json = nlohmann::json;

AgentProfile known(const char* name, const char* command, std::vector<std::string> arguments)
{
    AgentProfile profile;
    profile.name = name;
    profile.command = command;
    profile.arguments = std::move(arguments);
    return profile;
}

std::string textOf(const json& object, const char* key)
{
    const auto found = object.find(key);
    if (found == object.end() || !found->is_string())
    {
        return {};
    }
    return found->get<std::string>();
}

bool blank(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string trimmed(const std::string& text)
{
    std::size_t begin = 0;
    std::size_t end = text.size();
    while (begin < end && blank(text[begin]))
    {
        ++begin;
    }
    while (end > begin && blank(text[end - 1]))
    {
        --end;
    }
    return text.substr(begin, end - begin);
}
} // namespace

const AgentProfile* AgentSettings::current() const
{
    for (const AgentProfile& agent : agents)
    {
        if (agent.name == chosen)
        {
            return &agent;
        }
    }
    return agents.empty() ? nullptr : &agents.front();
}

AgentProfile* AgentSettings::find(const std::string& name)
{
    for (AgentProfile& agent : agents)
    {
        if (agent.name == name)
        {
            return &agent;
        }
    }
    return nullptr;
}

std::string AgentSettings::freeName(const std::string& wanted) const
{
    const std::string base = trimmed(wanted).empty() ? std::string("Agent") : trimmed(wanted);
    const auto taken = [this](const std::string& name) {
        return std::any_of(agents.begin(), agents.end(), [&](const AgentProfile& agent) { return agent.name == name; });
    };
    if (!taken(base))
    {
        return base;
    }
    for (int number = 2;; ++number)
    {
        const std::string name = base + " " + std::to_string(number);
        if (!taken(name))
        {
            return name;
        }
    }
}

const std::vector<AgentProfile>& knownAgents()
{
    // The first two are adapters that npm brings the first time they are asked for; the
    // others are the agent's own program, which has to be installed.
    static const std::vector<AgentProfile> agents = {
        known("Claude", "npx", {"-y", "@agentclientprotocol/claude-agent-acp"}),
        known("Codex", "npx", {"-y", "@agentclientprotocol/codex-acp"}),
        known("Gemini CLI", "gemini", {"--acp"}),
        known("GitHub Copilot CLI", "copilot", {"--acp"}),
        known("Cursor", "cursor-agent", {"acp"}),
        known("OpenCode", "opencode", {"acp"}),
        known("Goose", "goose", {"acp"}),
        known("Kiro", "kiro-cli", {"acp"}),
        known("Junie", "junie", {"--acp", "true"}),
        known("Mistral Vibe", "vibe-acp", {}),
    };
    return agents;
}

nlohmann::json agentSettingsToJson(const AgentSettings& settings)
{
    json agents = json::array();
    for (const AgentProfile& agent : settings.agents)
    {
        json entry = json::object();
        entry["name"] = agent.name;
        entry["command"] = agent.command;
        entry["arguments"] = agent.arguments;
        json environment = json::object();
        for (const auto& [name, value] : agent.environment)
        {
            environment[name] = value;
        }
        entry["environment"] = std::move(environment);
        agents.push_back(std::move(entry));
    }
    json out = json::object();
    out["agents"] = std::move(agents);
    out["chosen"] = settings.chosen;
    return out;
}

AgentSettings agentSettingsFromJson(const nlohmann::json& stored)
{
    AgentSettings settings;
    if (!stored.is_object())
    {
        return settings;
    }
    const auto agents = stored.find("agents");
    if (agents != stored.end() && agents->is_array())
    {
        for (const nlohmann::json& entry : *agents)
        {
            if (!entry.is_object())
            {
                continue;
            }
            AgentProfile agent;
            agent.name = trimmed(textOf(entry, "name"));
            agent.command = trimmed(textOf(entry, "command"));
            if (agent.name.empty() || agent.command.empty() || settings.find(agent.name))
            {
                continue;
            }
            const auto arguments = entry.find("arguments");
            if (arguments != entry.end() && arguments->is_array())
            {
                for (const nlohmann::json& argument : *arguments)
                {
                    if (argument.is_string())
                    {
                        agent.arguments.push_back(argument.get<std::string>());
                    }
                }
            }
            const auto environment = entry.find("environment");
            if (environment != entry.end() && environment->is_object())
            {
                for (auto variable = environment->begin(); variable != environment->end(); ++variable)
                {
                    if (variable.value().is_string() && !variable.key().empty())
                    {
                        agent.environment.emplace_back(variable.key(), variable.value().get<std::string>());
                    }
                }
            }
            settings.agents.push_back(std::move(agent));
        }
    }
    settings.chosen = textOf(stored, "chosen");
    if (!settings.find(settings.chosen))
    {
        settings.chosen = settings.agents.empty() ? std::string() : settings.agents.front().name;
    }
    return settings;
}

std::string joinArguments(const std::vector<std::string>& arguments)
{
    std::string line;
    for (const std::string& argument : arguments)
    {
        if (!line.empty())
        {
            line.push_back(' ');
        }
        const bool plain = !argument.empty() &&
                           std::none_of(argument.begin(), argument.end(), [](char c) { return blank(c) || c == '"'; });
        if (plain)
        {
            line += argument;
            continue;
        }
        line.push_back('"');
        for (const char c : argument)
        {
            if (c == '"' || c == '\\')
            {
                line.push_back('\\');
            }
            line.push_back(c);
        }
        line.push_back('"');
    }
    return line;
}

std::vector<std::string> splitArguments(const std::string& line)
{
    std::vector<std::string> arguments;
    std::size_t at = 0;
    while (at < line.size())
    {
        while (at < line.size() && blank(line[at]))
        {
            ++at;
        }
        if (at >= line.size())
        {
            break;
        }
        std::string argument;
        bool quoted = false;
        for (; at < line.size(); ++at)
        {
            const char c = line[at];
            if (quoted)
            {
                // Inside quotes a backslash keeps the quote or the backslash after it; before
                // anything else it is a backslash, as in a Windows path.
                if (c == '\\' && at + 1 < line.size() && (line[at + 1] == '"' || line[at + 1] == '\\'))
                {
                    argument.push_back(line[++at]);
                }
                else if (c == '"')
                {
                    quoted = false;
                }
                else
                {
                    argument.push_back(c);
                }
            }
            else if (c == '"')
            {
                quoted = true;
            }
            else if (blank(c))
            {
                break;
            }
            else
            {
                argument.push_back(c);
            }
        }
        arguments.push_back(std::move(argument));
    }
    return arguments;
}

std::string joinEnvironment(const std::vector<std::pair<std::string, std::string>>& environment)
{
    std::string text;
    for (const auto& [name, value] : environment)
    {
        text += name + "=" + value + "\n";
    }
    return text;
}

std::vector<std::pair<std::string, std::string>> splitEnvironment(const std::string& text)
{
    std::vector<std::pair<std::string, std::string>> environment;
    std::size_t begin = 0;
    while (begin <= text.size())
    {
        std::size_t end = text.find('\n', begin);
        if (end == std::string::npos)
        {
            end = text.size();
        }
        const std::string line = text.substr(begin, end - begin);
        begin = end + 1;
        const std::size_t equals = line.find('=');
        if (equals == std::string::npos)
        {
            continue;
        }
        const std::string name = trimmed(line.substr(0, equals));
        // The value keeps its blanks, but not the carriage return a pasted line may end with.
        std::string value = line.substr(equals + 1);
        if (!value.empty() && value.back() == '\r')
        {
            value.pop_back();
        }
        if (name.empty())
        {
            continue;
        }
        const auto same = std::find_if(environment.begin(), environment.end(), [&](const auto& variable) {
            return variable.first == name;
        });
        if (same != environment.end())
        {
            same->second = value;
        }
        else
        {
            environment.emplace_back(name, value);
        }
    }
    return environment;
}
