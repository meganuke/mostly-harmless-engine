#include "RemoteDebugView.h"

namespace
{

using json = nlohmann::json;

std::string textOf(const json& object, const char* key, const std::string& fallback = std::string())
{
    return object.is_object() && object.contains(key) && object[key].is_string() ? object[key].get<std::string>() : fallback;
}

int intOf(const json& object, const char* key, int fallback)
{
    return object.is_object() && object.contains(key) && object[key].is_number() ? object[key].get<int>() : fallback;
}

bool flagOf(const json& object, const char* key)
{
    return object.is_object() && object.contains(key) && object[key].is_boolean() && object[key].get<bool>();
}

json listOf(const json& object, const char* key)
{
    return object.is_object() && object.contains(key) && object[key].is_array() ? object[key] : json::array();
}

} // namespace

void RemoteDebugView::connect(int timeoutMs)
{
    closeSocket();
    behaviours = json::array();
    nodes = json::array();
    selected = -1;
    logText.clear();
    logCursor = 0;
    selectionStale = false;
    if (!connectTo(port, timeoutMs))
    {
        return;
    }
    refreshNodes();
    nextPoll = 0.0;
}

void RemoteDebugView::disconnect(const std::string& why)
{
    closeSocket();
    status = why;
    nodes = json::array();
    behaviours = json::array();
    selected = -1;
    sessionSelected = false;
    selectionStale = false;
}

void RemoteDebugView::update(bool itemActive)
{
    // What has come of the answer that is waited for, and the scene the game was to read
    // again once it answers.
    const bool told = tick();
    if (gameCameBack)
    {
        // It was not answering and is back: what the panel shows is asked for at once.
        gameCameBack = false;
        nextPoll = 0.0;
        if (!told && connected && !awaitingGame)
        {
            status = "Connected to 127.0.0.1:" + std::to_string(port);
        }
    }
    json asked;
    json answer;
    if (takeAnswer(asked, answer))
    {
        answered(asked, answer, itemActive);
    }
    // A game that stopped answering by itself: said for as long as it lasts, over the
    // error a request made meanwhile left there.
    if (awaitingGame && gameBusy)
    {
        status = "Waiting for the game to answer";
    }
    // What is selected is asked about before the next round of what the panel shows.
    if (connected && !awaitingGame && selectionStale)
    {
        selectionStale = false;
        const json body = selectionBody();
        if (!body.is_null())
        {
            post(body);
        }
    }
}

void RemoteDebugView::poll(double now)
{
    // One request at a time, and none while an answer is waited for: `update` takes each
    // answer as it comes and asks what follows it.
    if (!connected || awaitingGame || now < nextPoll)
    {
        return;
    }
    nextPoll = now + 0.25;
    post({{"type", "stats"}});
}

void RemoteDebugView::answered(const json& asked, const json& answer, bool itemActive)
{
    const std::string type = textOf(asked, "type");
    if (!answer.is_object())
    {
        return;
    }
    if (answer.contains("status") && answer["status"] == "error")
    {
        // The game's own error. The round, if this was one, ends here.
        status = (type == "reload_scene" ? "Reload scene: " : "") + textOf(answer, "message", "error");
        return;
    }
    // A round of what the panel shows: each answer asks for what follows it.
    if (type == "stats")
    {
        takeStats(answer);
        post({{"type", "log"}, {"after", logCursor}});
    }
    else if (type == "log")
    {
        takeLog(answer);
        // The rest would write over what the user is changing.
        if (!itemActive)
        {
            post({{"type", "frame"}});
        }
    }
    else if (type == "frame")
    {
        frame = answer;
        post({{"type", "replay"}, {"action", "status"}});
    }
    else if (type == "replay")
    {
        replay = answer;
        if (textOf(asked, "action") == "status")
        {
            post({{"type", "list_nodes"}});
        }
    }
    else if (type == "list_nodes")
    {
        if (!itemActive)
        {
            takeNodes(answer);
        }
    }
    else if (type == "behaviours")
    {
        // Of what is still selected: another may have been chosen since.
        if (asked == selectionBody())
        {
            behaviours = listOf(answer, "behaviours");
        }
    }
    else if (type == "set_frame")
    {
        // A late answer to what the user set.
        frame = answer;
    }
    else if (type == "reload_scene")
    {
        // One the game took is not given here (RemoteDebugLink): this one it refused.
        if (answer.contains("error"))
        {
            status = "Reload scene: " + answer["error"].dump();
        }
    }
}

void RemoteDebugView::takeStats(const json& answer)
{
    stats = textOf(answer, "text");
    if (flagOf(answer, "paused"))
    {
        runState = intOf(answer, "step", 0) > 0 ? "Stepping" : "Paused";
    }
    else
    {
        runState = "Running";
    }
}

void RemoteDebugView::takeLog(const json& answer)
{
    if (flagOf(answer, "gap"))
    {
        logText += "...\n";
    }
    for (const json& line : listOf(answer, "lines"))
    {
        logText += "[";
        logText += textOf(line, "level", "info");
        logText += "] ";
        logText += textOf(line, "text");
        logText += "\n";
    }
    if (answer.contains("next") && answer["next"].is_number())
    {
        logCursor = answer["next"].get<std::uint64_t>();
    }
    constexpr std::size_t kMaxLog = 48u * 1024u;
    if (logText.size() > kMaxLog)
    {
        logText.erase(0, logText.size() - kMaxLog);
        const std::size_t cut = logText.find('\n');
        if (cut != std::string::npos)
        {
            logText.erase(0, cut + 1);
        }
    }
}

void RemoteDebugView::takeNodes(const json& answer)
{
    const int previous = selected;
    nodes = listOf(answer, "nodes");
    selected = -1;
    if (sessionSelected)
    {
        return;
    }
    for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
    {
        const json& node = nodes[static_cast<std::size_t>(i)];
        if (textOf(node, "scene") == selectedScene && textOf(node, "path") == selectedPath && intOf(node, "index", 0) == selectedNodeIndex)
        {
            selected = i;
            break;
        }
    }
    if (selected < 0 && previous >= 0)
    {
        // The node that was selected is gone, and its behaviours with it.
        behaviours = json::array();
        selectionStale = false;
    }
}

json RemoteDebugView::selectionBody() const
{
    json body = json::object();
    body["type"] = "behaviours";
    if (sessionSelected)
    {
        body["session"] = true;
    }
    else if (selected >= 0 && selected < static_cast<int>(nodes.size()))
    {
        body["scene"] = selectedScene;
        body["path"] = selectedPath;
        body["nodeIndex"] = selectedNodeIndex;
    }
    else
    {
        return nullptr;
    }
    return body;
}

bool RemoteDebugView::ask(const json& body, json& response, const char* what, int timeoutMs)
{
    // Asked of a game that is not answering, it would stop the editor for as long as the
    // request waits, and answer nothing.
    if (!connected || notAnswering())
    {
        return false;
    }
    std::string error;
    if (!request(body, response, error, timeoutMs))
    {
        status = std::string(what ? what : "") + error;
        return false;
    }
    return true;
}

void RemoteDebugView::selectNode(int index)
{
    if (index < 0 || index >= static_cast<int>(nodes.size()))
    {
        return;
    }
    const json& node = nodes[static_cast<std::size_t>(index)];
    sessionSelected = false;
    selected = index;
    selectedScene = textOf(node, "scene");
    selectedPath = textOf(node, "path");
    selectedNodeIndex = intOf(node, "index", 0);
    behaviours = json::array();
    selectionStale = connected;
}

void RemoteDebugView::selectSession()
{
    sessionSelected = true;
    selected = -1;
    behaviours = json::array();
    selectionStale = connected;
}

void RemoteDebugView::refreshNodes()
{
    json response;
    if (ask({{"type", "list_nodes"}}, response))
    {
        takeNodes(response);
    }
    // The behaviours shown stay until those read again have come.
    selectionStale = connected && !selectionBody().is_null();
}

void RemoteDebugView::sendControl(const char* command)
{
    json response;
    if (ask({{"type", command}}, response))
    {
        nextPoll = 0.0;
    }
}

void RemoteDebugView::sendFrame(const char* field, bool value)
{
    json body = json::object();
    body["type"] = "set_frame";
    body[field] = value;
    json response;
    if (ask(body, response))
    {
        frame = std::move(response);
    }
}

void RemoteDebugView::sendReplay(const char* action)
{
    json response;
    if (!ask({{"type", "replay"}, {"action", action}}, response, "Replay: "))
    {
        return;
    }
    replay = std::move(response);
    status = std::string("Replay ") + action;
}

void RemoteDebugView::sendNode(const char* field, const json& value)
{
    json body = json::object();
    body["type"] = "set_node";
    body["scene"] = selectedScene;
    body["path"] = selectedPath;
    body["nodeIndex"] = selectedNodeIndex;
    body[field] = value;
    json response;
    if (!ask(body, response) || selected < 0 || selected >= static_cast<int>(nodes.size()))
    {
        return;
    }
    json& node = nodes[static_cast<std::size_t>(selected)];
    for (const char* key : {"active", "activeInHierarchy", "position", "rotation", "scale"})
    {
        if (response.contains(key))
        {
            node[key] = response[key];
        }
    }
}

void RemoteDebugView::sendField(int behaviourIndex, const std::string& name)
{
    if (!behaviours.is_array() || behaviourIndex < 0 || behaviourIndex >= static_cast<int>(behaviours.size()))
    {
        return;
    }
    json& behaviour = behaviours[static_cast<std::size_t>(behaviourIndex)];
    if (!behaviour.is_object() || !behaviour.contains("fields") || !behaviour["fields"].is_object() || !behaviour["fields"].contains(name))
    {
        return;
    }
    // Which of the node's behaviours of that type it is.
    const std::string behaviourType = textOf(behaviour, "type");
    int typeIndex = 0;
    for (int earlier = 0; earlier < behaviourIndex; ++earlier)
    {
        typeIndex += textOf(behaviours[static_cast<std::size_t>(earlier)], "type") == behaviourType ? 1 : 0;
    }
    json body = json::object();
    body["type"] = "set_field";
    body["behaviour"] = behaviourType;
    body["index"] = typeIndex;
    body["field"] = name;
    body["value"] = behaviour["fields"][name];
    if (sessionSelected)
    {
        body["session"] = true;
    }
    else
    {
        body["scene"] = selectedScene;
        body["path"] = selectedPath;
        body["nodeIndex"] = selectedNodeIndex;
    }
    json response;
    if (ask(body, response) && response.contains("fields"))
    {
        behaviour["fields"] = response["fields"];
    }
}

void RemoteDebugView::reloadBehaviours()
{
    json response;
    if (!ask({{"type", "reload_behaviours"}}, response, "", 8000))
    {
        return;
    }
    nextPoll = 0.0;
    const int created = intOf(response, "created", 0);
    const int skipped = intOf(response, "skipped", 0);
    status = "Reloaded behaviours (" + std::to_string(created) + " created";
    if (skipped > 0)
    {
        status += ", " + std::to_string(skipped) + " skipped";
    }
    status += "). Runtime state was reset.";
}
