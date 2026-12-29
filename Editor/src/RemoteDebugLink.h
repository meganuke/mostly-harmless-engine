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
    // The game answers nothing for now, and an answer of its that is still to come is waited
    // for without stopping the editor: the one to a ping that went after a reload_scene, or
    // the one to a request the game did not answer in time. A request made meanwhile answers
    // game_loading.
    bool awaitingGame = false;
    // That wait began because the game stopped answering by itself, such as one that loads
    // its next scene from its own code, and not because it was told to read a scene again.
    bool gameBusy = false;
    std::string awaitBuffer;
    // The game answered again: the panel takes it from there.
    bool gameCameBack = false;
    // A scene to reload that was asked for while the game was not answering.
    bool reloadQueued = false;
    std::string reloadQueuedScene;

    bool hasSocket() const { return m_socket != kNoSocket; }
    void closeSocket();

    // Connects to 127.0.0.1:port within timeoutMs and asks the game for a first answer, for
    // which it waits 750 ms. False, with `status` saying why, when no game listens there, or
    // when it does not answer: no connection is kept then.
    bool connectTo(int port, int timeoutMs);

    // One request and its answer. False with `error`:
    // - not_connected: there is no connection, or the game closed it.
    // - game_loading: an answer of the game's is still waited for (awaitingGame) and did not
    //   come by the timeout. The connection stays.
    // - debug_timeout: the game did not answer this request in time. The connection stays,
    //   and the answer, when it comes, is the sign that the game is back (awaitingGame,
    //   gameBusy); it is read as an answer to nothing.
    // - the game's own error, when it answers with one.
    bool request(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs = 750);

    // Asks the game whether it is there, without waiting for the answer.
    void beginAwaitGame();
    // Reads what has come of the answer that is waited for, until the deadline at most. True
    // when the game is back, or was not waited for.
    bool pumpAwaitGame(std::chrono::steady_clock::time_point deadline);

private:
    static constexpr std::intptr_t kNoSocket = -1;

    bool sendLine(const std::string& line, std::chrono::steady_clock::time_point deadline);
    bool exchange(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs, bool keepOnTimeout);

    // The system's handle: a SOCKET on Windows, a file descriptor elsewhere.
    std::intptr_t m_socket = kNoSocket;
};
