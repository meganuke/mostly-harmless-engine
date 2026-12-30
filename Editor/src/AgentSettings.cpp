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

std::string AgentSettings::rename(const std::string& name, const std::string& wanted)
{
    AgentProfile* agent = find(name);
    if (!agent)
    {
        return name;
    }
    const std::string clean = trimmed(wanted);
    if (clean.empty() || clean == agent->name || find(clean))
    {
        return agent->name;
    }
    if (chosen == agent->name)
    {
        chosen = clean;
    }
    agent->name = clean;
    return clean;
}

std::string trimmedAgentText(const std::string& text)
{
    return trimmed(text);
}

bool sameAgent(const AgentProfile& a, const AgentProfile& b)
{
    if (a.name != b.name || a.command != b.command || a.arguments != b.arguments || a.environment.size() != b.environment.size())
    {
        return false;
    }
    // The variables in any order: the file gives them back by name, whatever order they
    // were written in.
    auto mine = a.environment;
    auto theirs = b.environment;
    std::sort(mine.begin(), mine.end());
    std::sort(theirs.begin(), theirs.end());
    return mine == theirs;
}

AgentSettings mergeAgentSettings(const AgentSettings& base, const AgentSettings& mine, const AgentSettings& theirs)
{
    const auto in = [](const AgentSettings& settings, const std::string& name) -> const AgentProfile* {
        for (const AgentProfile& agent : settings.agents)
        {
            if (agent.name == name)
            {
                return &agent;
            }
        }
        return nullptr;
    };
    AgentSettings merged;
    for (const AgentProfile& agent : mine.agents)
    {
        const AgentProfile* was = in(base, agent.name);
        const AgentProfile* other = in(theirs, agent.name);
        if (!was)
        {
            // Added here, or given this name here.
            merged.agents.push_back(agent);
            continue;
        }
        const bool changedHere = !sameAgent(agent, *was);
        if (!other)
        {
            // Taken out by the other: gone, unless it was changed here since.
            if (changedHere)
            {
                merged.agents.push_back(agent);
            }
            continue;
        }
        merged.agents.push_back(changedHere ? agent : *other);
    }
    for (const AgentProfile& agent : theirs.agents)
    {
        // Added by the other. One that was here and is not now was taken out here.
        if (!in(base, agent.name) && !in(mine, agent.name))
        {
            merged.agents.push_back(agent);
        }
    }
    merged.chosen = in(merged, mine.chosen) ? mine.chosen : (in(merged, theirs.chosen) ? theirs.chosen : std::string());
    return merged;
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

const AgentKeptSession* AgentPanelKept::find(const std::string& project, const std::string& agent) const
{
    for (auto it = sessions.rbegin(); it != sessions.rend(); ++it)
    {
        if (it->project == project && it->agent == agent)
        {
            return &*it;
        }
    }
    return nullptr;
}

std::vector<AgentKeptSession> AgentPanelKept::of(const std::string& project, const std::string& agent) const
{
    std::vector<AgentKeptSession> found;
    for (auto it = sessions.rbegin(); it != sessions.rend(); ++it)
    {
        if (it->project == project && it->agent == agent)
        {
            found.push_back(*it);
        }
    }
    return found;
}

bool AgentPanelKept::keep(const AgentKeptSession& session)
{
    if (session.project.empty() || session.agent.empty() || session.sessionId.empty())
    {
        return false;
    }
    // The last of its agent in its project already, and known by the same words.
    const AgentKeptSession* last = find(session.project, session.agent);
    if (last && last->sessionId == session.sessionId && last->title == session.title)
    {
        return false;
    }
    forget(session.project, session.agent, session.sessionId);
    sessions.push_back(session);
    // No more than kMostEach of one agent in one project: the oldest of them goes.
    std::size_t same = 0;
    for (const AgentKeptSession& kept : sessions)
    {
        same += kept.project == session.project && kept.agent == session.agent ? 1 : 0;
    }
    for (auto it = sessions.begin(); same > kMostEach && it != sessions.end();)
    {
        if (it->project == session.project && it->agent == session.agent)
        {
            it = sessions.erase(it);
            --same;
        }
        else
        {
            ++it;
        }
    }
    if (sessions.size() > kMost)
    {
        sessions.erase(sessions.begin(), sessions.begin() + static_cast<std::ptrdiff_t>(sessions.size() - kMost));
    }
    return true;
}

bool AgentPanelKept::forget(const std::string& project, const std::string& agent, const std::string& sessionId)
{
    const std::size_t before = sessions.size();
    sessions.erase(
        std::remove_if(
            sessions.begin(), sessions.end(),
            [&](const AgentKeptSession& kept) { return kept.project == project && kept.agent == agent && kept.sessionId == sessionId; }),
        sessions.end());
    return sessions.size() != before;
}

nlohmann::json agentPanelKeptToJson(const AgentPanelKept& kept)
{
    nlohmann::json stored = nlohmann::json::object();
    stored["open"] = kept.open;
    stored["sessions"] = nlohmann::json::array();
    for (const AgentKeptSession& session : kept.sessions)
    {
        nlohmann::json entry = nlohmann::json::object();
        entry["project"] = session.project;
        entry["agent"] = session.agent;
        entry["sessionId"] = session.sessionId;
        entry["title"] = session.title;
        if (session.when > 0)
        {
            entry["when"] = session.when;
        }
        stored["sessions"].push_back(std::move(entry));
    }
    return stored;
}

AgentPanelKept agentPanelKeptFromJson(const nlohmann::json& stored)
{
    AgentPanelKept kept;
    if (!stored.is_object())
    {
        return kept;
    }
    const auto open = stored.find("open");
    kept.open = open != stored.end() && open->is_boolean() && open->get<bool>();
    const auto sessions = stored.find("sessions");
    if (sessions == stored.end() || !sessions->is_array())
    {
        return kept;
    }
    const auto words = [](const nlohmann::json& entry, const char* key) {
        const auto found = entry.find(key);
        return found != entry.end() && found->is_string() ? found->get<std::string>() : std::string();
    };
    for (const nlohmann::json& entry : *sessions)
    {
        if (!entry.is_object())
        {
            continue;
        }
        AgentKeptSession session;
        session.project = words(entry, "project");
        session.agent = words(entry, "agent");
        session.sessionId = words(entry, "sessionId");
        session.title = words(entry, "title");
        if (const auto when = entry.find("when"); when != entry.end() && when->is_number_integer())
        {
            session.when = std::max<long long>(when->get<long long>(), 0);
        }
        // In the order they were kept: of two of one id, the later is the one kept.
        kept.forget(session.project, session.agent, session.sessionId);
        kept.keep(session);
    }
    return kept;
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
