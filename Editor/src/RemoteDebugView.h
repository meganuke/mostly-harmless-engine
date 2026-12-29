#pragma once

#include "RemoteDebugLink.h"

#include <cstdint>
#include <string>

// What the Remote debugger panel knows of the running game, and how it asks for it over its
// connection (RemoteDebugLink). It draws nothing and knows nothing of the editor: the panel
// draws what is kept here, and EditorTests runs it against a game played by the test.
//
// What the panel shows again and again (the stats, the log, the frame, the tape and the
// nodes) is asked for without waiting, one request after the other as each answer comes
// (poll, update): a game slow to answer does not stop the editor. What the user does (a
// button, a field) is asked and waited for, and is not asked at all of a game that is not
// answering.
struct RemoteDebugView : RemoteDebugLink
{
    int port = 1314;
    std::string runState;
    std::string stats;
    nlohmann::json frame = nlohmann::json::object();
    nlohmann::json replay = nlohmann::json::object();
    std::string logText;
    std::uint64_t logCursor = 0;
    nlohmann::json nodes = nlohmann::json::array();
    // What is selected: a node, by its place in `nodes` and by what names it in the game,
    // or the session.
    int selected = -1;
    bool sessionSelected = false;
    std::string selectedScene;
    std::string selectedPath;
    int selectedNodeIndex = 0;
    nlohmann::json behaviours = nlohmann::json::array();
    // When the game is asked next for what the panel shows, in the seconds `poll` is given.
    double nextPoll = 0.0;
    // The behaviours of what is selected are to be read: `update` asks for them once no
    // answer is waited for.
    bool selectionStale = false;

    // Connects to the port (connectTo) and reads the game's nodes.
    void connect(int timeoutMs);
    // Lets go of the game and of what was known of it, with `why` as the status.
    void disconnect(const std::string& why);

    // Once a frame, whether the panel is shown or not: takes what the game has answered and
    // asks what comes next. `itemActive`: the user holds a widget, and the nodes are not
    // written over by what the game says meanwhile.
    void update(bool itemActive);
    // While the panel is shown, with the time in seconds: begins a round of what the panel
    // shows when it is time for one, four times a second, without waiting for any of it.
    void poll(double now);

    // A request for something the user did, waited for. False, with `what` and the reason
    // as the status, when it fails. None is made of a game that is not answering: false
    // then, with the status left to say what is waited for.
    bool ask(const nlohmann::json& body, nlohmann::json& response, const char* what = "", int timeoutMs = kRequestWaitMs);
    void selectNode(int index);
    void selectSession();
    // Reads the nodes again, and the behaviours of what is selected.
    void refreshNodes();
    void sendControl(const char* command);
    void sendFrame(const char* field, bool value);
    void sendReplay(const char* action);
    void sendNode(const char* field, const nlohmann::json& value);
    // Sets, in the game, that field of one of `behaviours` to the value it has there.
    void sendField(int behaviourIndex, const std::string& name);
    void reloadBehaviours();

private:
    // The request for the behaviours of what is selected; null when nothing is.
    nlohmann::json selectionBody() const;
    void answered(const nlohmann::json& asked, const nlohmann::json& answer, bool itemActive);
    void takeStats(const nlohmann::json& answer);
    void takeLog(const nlohmann::json& answer);
    void takeNodes(const nlohmann::json& answer);
};
