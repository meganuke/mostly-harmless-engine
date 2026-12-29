#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <cstdint>
#include <string>

// The editor's end of the connection to a running game's debug port
// (docs/guide/debugging.md): one socket to 127.0.0.1 and one request at a time, each answered
// with one line of JSON. It draws nothing and knows nothing of the editor: the Remote debugger
// panel is built on it, and EditorTests runs it against a game played by the test.
struct RemoteDebugLink
{
    RemoteDebugLink() = default;
    RemoteDebugLink(const RemoteDebugLink&) = delete;
    RemoteDebugLink& operator=(const RemoteDebugLink&) = delete;
    ~RemoteDebugLink();

    // True from a connection made until closeSocket, or until the game closes its end.
    bool connected = false;
    // What the panel shows of the connection.
    std::string status;
    int requestId = 1;
    // An answer of the game's is still to come, and is waited for without stopping the
    // editor: the one to a request that was posted, the one to a ping that went after a
    // reload_scene, or the one to a request the game did not answer in time. A request made
    // meanwhile waits for it first, and answers game_loading when it does not come.
    bool awaitingGame = false;
    // That wait has lasted longer than a request waits because the game stopped answering
    // by itself, such as one that loads its next scene from its own code, and not because
    // it was told to read a scene again.
    bool gameBusy = false;
    std::string awaitBuffer;
    // The game answered again after it was not answering: the panel takes it from there.
    bool gameCameBack = false;
    // A scene the game is to be told to read again once it answers: asked for while it was
    // not answering, or given up by the game's port before its game took it.
    bool reloadQueued = false;
    std::string reloadQueuedScene;

    bool hasSocket() const { return m_socket != kNoSocket; }
    void closeSocket();

    // The game is known not to answer for now: it reads a scene again, or it stopped
    // answering by itself. Not so while a posted request's answer is only on its way.
    bool notAnswering() const { return awaitingGame && !m_posted; }

    // Connects to 127.0.0.1:port within timeoutMs and asks the game for a first answer, for
    // which it waits 750 ms. False, with `status` saying why, when no game listens there, or
    // when it does not answer: no connection is kept then.
    bool connectTo(int port, int timeoutMs);

    // One request and its answer. False with `error`:
    // - not_connected: there is no connection, or the game closed it.
    // - game_loading: an answer of the game's is still waited for (awaitingGame) and did not
    //   come by the timeout. The connection stays.
    // - debug_timeout: the game did not answer this request in time, or its port gave the
    //   request up because the game did not take it in the seconds the port waits. The
    //   connection stays and the game is waited for (awaitingGame, gameBusy). An answer
    //   that comes late is the sign that the game is back, and takeAnswer gives it.
    // - the game's own error, when it answers with one.
    bool request(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs = kRequestWaitMs);

    // Sends a request and does not wait for its answer, which pumpAwaitGame reads and
    // takeAnswer gives: what is asked again and again goes this way, so that a game slow to
    // answer does not stop the editor. One request at a time: false when an answer is still
    // waited for, and when there is no connection. An answer that has not come in the time
    // a request waits makes the game one that is not answering (gameBusy).
    bool post(const nlohmann::json& body);
    // The answer to a request that was posted, or to one that timed out, once it has come:
    // what was asked, as it was given, and what the game said. True once for each answer.
    bool takeAnswer(nlohmann::json& asked, nlohmann::json& answer);

    // Tells the game to read a scene again from its file ("" for the one it shows). True
    // when the game took it or will: a game that is not answering is told once it is back
    // (reloadQueued), and so is one whose port gave the request up. False, with `status`
    // saying why, when there is no connection or the game refuses.
    bool reloadScene(const std::string& sceneFile, int timeoutMs = 3000);

    // Once a frame: reads what has come of the answer that is waited for, and tells the
    // game the scene it was to read again once it answers. True when it told that.
    bool tick();

    // Asks the game whether it is there, without waiting for the answer.
    void beginAwaitGame();
    // Reads what has come of the answer that is waited for, until the deadline at most. True
    // when the answer has come, or none was waited for.
    bool pumpAwaitGame(std::chrono::steady_clock::time_point deadline);

    // How long a request waits for its answer unless it says otherwise, in milliseconds.
    static constexpr int kRequestWaitMs = 750;

private:
    static constexpr std::intptr_t kNoSocket = -1;

    bool sendLine(const std::string& line, std::chrono::steady_clock::time_point deadline);
    bool exchange(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs, bool keepOnTimeout);
    // The game's port gave that request up: a scene it was to read again is told once more
    // when the game answers.
    void gaveUp(const nlohmann::json& asked);

    // The system's handle: a SOCKET on Windows, a file descriptor elsewhere.
    std::intptr_t m_socket = kNoSocket;
    // What the answer that is waited for is to, as it was given: null for a ping of the
    // link's own.
    nlohmann::json m_awaited;
    // That request was posted and has not waited longer than a request waits: its answer
    // is on its way, and the game is not taken as one that does not answer.
    bool m_posted = false;
    std::chrono::steady_clock::time_point m_postedAt;
    // An answer that came to a request of the caller's, until takeAnswer gives it.
    bool m_answered = false;
    nlohmann::json m_answeredAsked;
    nlohmann::json m_answer;
};
