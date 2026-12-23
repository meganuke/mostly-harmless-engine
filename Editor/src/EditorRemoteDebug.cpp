#include "EditorRemoteDebug.h"
#include "TextureCompress.h"

#include "BehaviourModule.h"

#include "MostlyHarmless/Paths.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#define MH_REMOTE_DEBUG 1
#elif defined(__linux__) || defined(__APPLE__)
#include <arpa/inet.h>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>
#define MH_REMOTE_DEBUG 1
#else
#define MH_REMOTE_DEBUG 0
#endif

#include <imgui.h>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace
{

#if defined(__linux__) || defined(__APPLE__)
// The names the code below was written with, over what Linux has: a socket is a file
// descriptor, and the game's process is its process id kept in a handle.
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
using HANDLE = void*;
constexpr unsigned WAIT_TIMEOUT = 258;
constexpr int WSAEWOULDBLOCK = EWOULDBLOCK;
constexpr int WSAEINPROGRESS = EINPROGRESS;
constexpr int WSAEINVAL = EINVAL;
// A game that closed its end must not end the editor with SIGPIPE.
#if defined(__APPLE__)
// macOS has no such flag for send: the socket itself is told (SO_NOSIGPIPE, where it is made).
constexpr int kSendFlags = 0;
#else
constexpr int kSendFlags = MSG_NOSIGNAL;
#endif

int closesocket(SOCKET socket)
{
    return ::close(socket);
}

int WSAGetLastError()
{
    return errno;
}

pid_t processId(HANDLE process)
{
    return static_cast<pid_t>(reinterpret_cast<std::intptr_t>(process));
}

// Only ever asked with no wait: is the process still there. One that has ended is collected here.
unsigned WaitForSingleObject(HANDLE process, unsigned)
{
    int status = 0;
    return waitpid(processId(process), &status, WNOHANG) == 0 ? WAIT_TIMEOUT : 0u;
}

void CloseHandle(HANDLE)
{
}

void TerminateProcess(HANDLE process, int)
{
    if (kill(processId(process), SIGTERM) == 0)
    {
        int status = 0;
        // The player closes on SIGTERM. One that does not within two seconds is killed.
        for (int i = 0; i < 200 && waitpid(processId(process), &status, WNOHANG) == 0; ++i)
        {
            usleep(10000);
            if (i == 199)
            {
                kill(processId(process), SIGKILL);
                waitpid(processId(process), &status, 0);
            }
        }
    }
}

struct WinsockLifetime
{
    bool m_ok = true;
};

WinsockLifetime& winsockLifetime()
{
    static WinsockLifetime lifetime;
    return lifetime;
}

bool setNonBlocking(SOCKET socket)
{
    const int flags = fcntl(socket, F_GETFL, 0);
    return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

#if defined(_WIN32)
constexpr int kSendFlags = 0;

struct WinsockLifetime
{
    WinsockLifetime()
    {
        WSADATA data{};
        m_ok = WSAStartup(MAKEWORD(2, 2), &data) == 0;
    }
    ~WinsockLifetime()
    {
        if (m_ok)
        {
            WSACleanup();
        }
    }
    bool m_ok = false;
};

WinsockLifetime& winsockLifetime()
{
    static WinsockLifetime lifetime;
    return lifetime;
}

bool setNonBlocking(SOCKET socket)
{
    u_long mode = 1;
    return ioctlsocket(socket, FIONBIO, &mode) == 0;
}
#endif

#if MH_REMOTE_DEBUG

bool waitSocket(SOCKET socket, bool write, int timeoutMs)
{
    fd_set set;
    FD_ZERO(&set);
    FD_SET(socket, &set);
    timeval timeout{};
    timeout.tv_sec = timeoutMs / 1000;
    timeout.tv_usec = (timeoutMs % 1000) * 1000;
    // The first argument is ignored on Windows and is the highest descriptor plus one elsewhere.
    const int ready = ::select(
        static_cast<int>(socket) + 1, write ? nullptr : &set, write ? &set : nullptr, nullptr, &timeout);
    return ready > 0;
}

struct Client
{
    bool open = false;
    int port = 1314;
    SOCKET socket = INVALID_SOCKET;
    bool connected = false;
    // The game reads a scene again each time the editor saves it.
    bool livePreview = false;
    // Play started a texture compression and starts the game when it ends.
    bool waitingForTextures = false;
    std::string status = "Start the game with --debug-port 1314";
    std::string runState;
    std::string stats;
    nlohmann::json frame = nlohmann::json::object();
    nlohmann::json replay = nlohmann::json::object();
    std::string logText;
    std::uint64_t logCursor = 0;
    nlohmann::json nodes = nlohmann::json::array();
    int selected = -1;
    bool sessionSelected = false;
    std::string selectedScene;
    std::string selectedPath;
    int selectedNodeIndex = 0;
    nlohmann::json behaviours = nlohmann::json::array();
    double nextPoll = 0.0;
    int requestId = 1;
    HANDLE gameProcess = nullptr;
    double connectUntil = 0.0;
    double nextConnectTry = 0.0;
    // The game was told to read a scene again and answers nothing while it loads it. A ping
    // went after that command, and its answer, which comes when the game is back, is waited
    // for without stopping the editor. A request made meanwhile answers game_loading.
    bool awaitingGame = false;
    std::string awaitBuffer;
    // The game answered that ping: tickGame takes it from there.
    bool gameCameBack = false;
    // A scene to reload that was asked for while the game was still loading the last one.
    bool reloadQueued = false;
    std::string reloadQueuedScene;

    void closeSocket()
    {
        if (socket != INVALID_SOCKET)
        {
            closesocket(socket);
            socket = INVALID_SOCKET;
        }
        connected = false;
        awaitingGame = false;
        awaitBuffer.clear();
        gameCameBack = false;
        reloadQueued = false;
        reloadQueuedScene.clear();
    }

    // False when the line could not be sent whole by the deadline.
    bool sendLine(const std::string& line, std::chrono::steady_clock::time_point deadline)
    {
        int sent = 0;
        while (sent < static_cast<int>(line.size()))
        {
            if (std::chrono::steady_clock::now() > deadline)
            {
                return false;
            }
            const int n = ::send(socket, line.data() + sent, static_cast<int>(line.size()) - sent, kSendFlags);
            if (n > 0)
            {
                sent += n;
                continue;
            }
            if (!waitSocket(socket, true, 50))
            {
                continue;
            }
        }
        return true;
    }

    // Asks the game whether it is there. It answers once it has loaded its scene.
    void beginAwaitGame()
    {
        if (socket == INVALID_SOCKET)
        {
            return;
        }
        const nlohmann::json probe = {{"type", "ping"}, {"id", requestId++}};
        if (!sendLine(probe.dump() + "\n", std::chrono::steady_clock::now() + std::chrono::milliseconds(750)))
        {
            status = "debug_timeout";
            closeSocket();
            return;
        }
        awaitingGame = true;
        awaitBuffer.clear();
        gameCameBack = false;
    }

    // Reads what has come of that answer, waiting until the deadline at most. True when
    // the game is back, or was not waited for.
    bool pumpAwaitGame(std::chrono::steady_clock::time_point deadline)
    {
        while (awaitingGame && socket != INVALID_SOCKET)
        {
            char chunk[2048];
            const int n = ::recv(socket, chunk, sizeof(chunk), 0);
            if (n > 0)
            {
                awaitBuffer.append(chunk, chunk + n);
                const std::size_t end = awaitBuffer.find('\n');
                if (end == std::string::npos)
                {
                    continue;
                }
                const nlohmann::json answer = nlohmann::json::parse(awaitBuffer.substr(0, end), nullptr, false);
                awaitingGame = false;
                awaitBuffer.clear();
                // The game's port gives up on a command its game has not taken in a few
                // seconds, and says so: the scene is still loading. Asked again.
                if (answer.is_object() && answer.contains("message") && answer["message"].is_string() &&
                    answer["message"].get<std::string>() == "debug_timeout")
                {
                    beginAwaitGame();
                    continue;
                }
                gameCameBack = true;
                return true;
            }
            const int code = n < 0 ? WSAGetLastError() : 0;
#if defined(_WIN32)
            const bool later = n < 0 && code == WSAEWOULDBLOCK;
#else
            const bool later = n < 0 && (code == EWOULDBLOCK || code == EAGAIN || code == EINTR);
#endif
            if (!later)
            {
                // The game closed its end, or is gone.
                closeSocket();
                status = "The game closed the connection";
                return false;
            }
            const auto now = std::chrono::steady_clock::now();
            if (now >= deadline)
            {
                return false;
            }
            const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
            waitSocket(socket, false, static_cast<int>(std::min<long long>(50, std::max<long long>(1, left))));
        }
        return !awaitingGame && socket != INVALID_SOCKET;
    }

    bool request(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs = 750)
    {
        if (socket == INVALID_SOCKET)
        {
            error = "not_connected";
            return false;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
        if (awaitingGame && !pumpAwaitGame(deadline))
        {
            // Still loading: the connection stays, with the answer that is waited for to come.
            error = socket == INVALID_SOCKET ? "not_connected" : "game_loading";
            return false;
        }
        nlohmann::json payload = body;
        payload["id"] = requestId++;
        const std::string line = payload.dump() + "\n";
        if (!sendLine(line, deadline))
        {
            error = "debug_timeout";
            closeSocket();
            return false;
        }

        std::string buffer;
        char chunk[2048];
        while (buffer.find('\n') == std::string::npos)
        {
            if (std::chrono::steady_clock::now() > deadline)
            {
                error = "debug_timeout";
                closeSocket();
                return false;
            }
            const int n = ::recv(socket, chunk, sizeof(chunk), 0);
            if (n > 0)
            {
                buffer.append(chunk, chunk + n);
                continue;
            }
            if (n == 0)
            {
                error = "not_connected";
                closeSocket();
                return false;
            }
            if (!waitSocket(socket, false, 50))
            {
                continue;
            }
        }
        const std::string one = buffer.substr(0, buffer.find('\n'));
        try
        {
            response = nlohmann::json::parse(one);
        }
        catch (const std::exception& ex)
        {
            error = ex.what();
            return false;
        }
        if (response.contains("status") && response["status"] == "error")
        {
            error = response.value("message", "error");
            return false;
        }
        // The game loads the scene right after this answer, and is silent until it is done.
        if (body.contains("type") && body["type"].is_string() && body["type"].get<std::string>() == "reload_scene" &&
            !response.contains("error"))
        {
            beginAwaitGame();
        }
        return true;
    }

    bool gameRunning()
    {
        if (!gameProcess)
        {
            return false;
        }
        if (WaitForSingleObject(gameProcess, 0) == WAIT_TIMEOUT)
        {
            return true;
        }
        CloseHandle(gameProcess);
        gameProcess = nullptr;
        return false;
    }

    void connect(int timeoutMs)
    {
        closeSocket();
        behaviours = nlohmann::json::array();
        nodes = nlohmann::json::array();
        selected = -1;
        logText.clear();
        logCursor = 0;
        if (!winsockLifetime().m_ok)
        {
            status = "WSAStartup failed";
            return;
        }
        if (port < 1 || port > 65535)
        {
            status = "Port is 1 to 65535";
            return;
        }
        socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (socket == INVALID_SOCKET || !setNonBlocking(socket))
        {
            closeSocket();
            status = "socket() failed";
            return;
        }
#if defined(__APPLE__)
        {
            // A game that closed its end must not end the editor with SIGPIPE.
            const int on = 1;
            setsockopt(socket, SOL_SOCKET, SO_NOSIGPIPE, &on, sizeof(on));
        }
#endif
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(static_cast<unsigned short>(port));
        ::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
        const int result = ::connect(socket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
        if (result != 0)
        {
            const int code = WSAGetLastError();
            if (code != WSAEWOULDBLOCK && code != WSAEINPROGRESS && code != WSAEINVAL)
            {
                closeSocket();
                status = "Could not connect to 127.0.0.1:" + std::to_string(port);
                return;
            }
            if (!waitSocket(socket, true, timeoutMs))
            {
                closeSocket();
                status = "Could not connect to 127.0.0.1:" + std::to_string(port);
                return;
            }
            int soError = 0;
#if defined(_WIN32)
            int soLen = sizeof(soError);
#else
            socklen_t soLen = sizeof(soError);
#endif
            ::getsockopt(socket, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&soError), &soLen);
            if (soError != 0)
            {
                closeSocket();
                status = "Could not connect to 127.0.0.1:" + std::to_string(port);
                return;
            }
        }
        connected = true;
        status = "Connected to 127.0.0.1:" + std::to_string(port);
        nlohmann::json response;
        std::string error;
        if (!request({{"type", "ping"}}, response, error))
        {
            status = error;
            return;
        }
        refreshNodes();
        poll(true);
    }

    void refreshNodesPreservingSelection()
    {
        nlohmann::json response;
        std::string error;
        if (!request({{"type", "list_nodes"}}, response, error))
        {
            status = error;
            return;
        }
        const bool session = sessionSelected;
        const std::string scene = selectedScene;
        const std::string path = selectedPath;
        const int index = selectedNodeIndex;
        const int previous = selected;
        nodes = response.value("nodes", nlohmann::json::array());
        if (!nodes.is_array())
        {
            nodes = nlohmann::json::array();
        }
        if (session)
        {
            selected = -1;
            return;
        }
        selected = -1;
        for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
        {
            const nlohmann::json& node = nodes[static_cast<std::size_t>(i)];
            if (node.value("scene", "") == scene && node.value("path", "") == path && node.value("index", 0) == index)
            {
                selected = i;
                break;
            }
        }
        if (selected < 0 && previous >= 0)
        {
            behaviours = nlohmann::json::array();
        }
    }

    void refreshNodes()
    {
        refreshNodesPreservingSelection();
        if (connected)
        {
            loadSelection();
        }
    }

    void loadSelection()
    {
        behaviours = nlohmann::json::array();
        if (!connected)
        {
            return;
        }
        nlohmann::json body = nlohmann::json::object();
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
            return;
        }
        nlohmann::json response;
        std::string error;
        if (!request(body, response, error))
        {
            status = error;
            return;
        }
        behaviours = response.value("behaviours", nlohmann::json::array());
    }

    void poll(bool force)
    {
        // Nothing is asked of a game that is loading: tickGame reads its answer when it comes.
        if (!connected || awaitingGame)
        {
            return;
        }
        const double now = ImGui::GetTime();
        if (!force && now < nextPoll)
        {
            return;
        }
        nextPoll = now + 0.25;
        nlohmann::json response;
        std::string error;
        if (!request({{"type", "stats"}}, response, error))
        {
            status = error;
            return;
        }
        stats = response.value("text", "");
        if (response.value("paused", false))
        {
            runState = response.value("step", 0) > 0 ? "Stepping" : "Paused";
        }
        else
        {
            runState = "Running";
        }
        if (!request({{"type", "log"}, {"after", logCursor}}, response, error))
        {
            status = error;
            return;
        }
        if (response.value("gap", false))
        {
            logText += "...\n";
        }
        if (response.contains("lines") && response["lines"].is_array())
        {
            for (const nlohmann::json& line : response["lines"])
            {
                logText += "[";
                logText += line.value("level", "info");
                logText += "] ";
                logText += line.value("text", "");
                logText += "\n";
            }
        }
        if (response.contains("next") && response["next"].is_number())
        {
            logCursor = response["next"].get<std::uint64_t>();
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
        if (!ImGui::IsAnyItemActive())
        {
            if (request({{"type", "frame"}}, response, error))
            {
                frame = std::move(response);
            }
            else
            {
                status = error;
                return;
            }
            if (request({{"type", "replay"}, {"action", "status"}}, response, error))
            {
                replay = std::move(response);
            }
            else
            {
                status = error;
                return;
            }
            refreshNodesPreservingSelection();
        }
    }

    void sendReplay(const char* action)
    {
        nlohmann::json response;
        std::string error;
        if (!request({{"type", "replay"}, {"action", action}}, response, error))
        {
            status = std::string("Replay: ") + error;
            return;
        }
        replay = std::move(response);
        status = std::string("Replay ") + action;
    }

    void sendFrame(const char* field, bool value)
    {
        nlohmann::json body = nlohmann::json::object();
        body["type"] = "set_frame";
        body[field] = value;
        nlohmann::json response;
        std::string error;
        if (!request(body, response, error))
        {
            status = error;
            return;
        }
        frame = std::move(response);
    }

    void sendControl(const char* command)
    {
        nlohmann::json response;
        std::string error;
        if (!request({{"type", command}}, response, error))
        {
            status = error;
            return;
        }
        poll(true);
    }

    bool reloadScene(const std::string& sceneFile)
    {
        // Still loading the scene it was told before: this one goes when it is back.
        if (awaitingGame && !pumpAwaitGame(std::chrono::steady_clock::now()))
        {
            if (socket == INVALID_SOCKET)
            {
                return false;
            }
            reloadQueued = true;
            reloadQueuedScene = sceneFile;
            return true;
        }
        nlohmann::json body = {{"type", "reload_scene"}};
        if (!sceneFile.empty())
        {
            body["scene"] = sceneFile;
        }
        nlohmann::json response;
        std::string error;
        if (!request(body, response, error, 3000))
        {
            status = error;
            return false;
        }
        if (response.contains("error"))
        {
            status = "Reload scene: " + response["error"].dump();
            return false;
        }
        status = "Reloading " + response.value("reloading", sceneFile);
        return true;
    }

    void reloadBehaviours()
    {
        nlohmann::json response;
        std::string error;
        if (!request({{"type", "reload_behaviours"}}, response, error, 8000))
        {
            status = error;
            return;
        }
        poll(true);
        if (!connected)
        {
            return;
        }
        const int created = response.value("created", 0);
        const int skipped = response.value("skipped", 0);
        status = "Reloaded behaviours (" + std::to_string(created) + " created";
        if (skipped > 0)
        {
            status += ", " + std::to_string(skipped) + " skipped";
        }
        status += "). Runtime state was reset.";
    }

    void drawFields(nlohmann::json& behaviour, int behaviourIndex)
    {
        if (!behaviour.contains("fields") || !behaviour["fields"].is_object())
        {
            return;
        }
        nlohmann::json& fields = behaviour["fields"];
        const nlohmann::json meta = behaviour.value("meta", nlohmann::json::array());
        for (const nlohmann::json& field : meta)
        {
            if (!field.is_object() || !field.contains("name") || !field["name"].is_string())
            {
                continue;
            }
            const std::string name = field["name"].get<std::string>();
            const std::string kind = field.value("kind", "float");
            const bool writable = field.value("writable", false);
            ImGui::PushID(name.c_str());
            if (!writable)
            {
                ImGui::BeginDisabled();
            }
            bool edited = false;
            if (kind == "bool")
            {
                bool value = fields.value(name, false);
                if (ImGui::Checkbox(name.c_str(), &value))
                {
                    fields[name] = value;
                    edited = true;
                }
            }
            else if (kind == "int" || kind == "enum")
            {
                int value = fields.value(name, 0);
                if (kind == "enum" && field.contains("enums") && field["enums"].is_array() && !field["enums"].empty())
                {
                    const int count = static_cast<int>(field["enums"].size());
                    if (value < 0)
                    {
                        value = 0;
                    }
                    if (value >= count)
                    {
                        value = count - 1;
                    }
                    const std::string label = field["enums"][static_cast<std::size_t>(value)].is_string()
                        ? field["enums"][static_cast<std::size_t>(value)].get<std::string>()
                        : std::to_string(value);
                    if (ImGui::BeginCombo(name.c_str(), label.c_str()))
                    {
                        for (int i = 0; i < count; ++i)
                        {
                            const std::string option = field["enums"][static_cast<std::size_t>(i)].is_string()
                                ? field["enums"][static_cast<std::size_t>(i)].get<std::string>()
                                : std::to_string(i);
                            if (ImGui::Selectable(option.c_str(), i == value))
                            {
                                fields[name] = i;
                                edited = true;
                            }
                        }
                        ImGui::EndCombo();
                    }
                }
                else if (ImGui::DragInt(name.c_str(), &value))
                {
                    fields[name] = value;
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    edited = true;
                }
            }
            else if (kind == "string")
            {
                char text[512];
                const std::string current = fields.value(name, "");
                std::snprintf(text, sizeof(text), "%s", current.c_str());
                if (ImGui::InputText(name.c_str(), text, sizeof(text)))
                {
                    fields[name] = text;
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    edited = true;
                }
            }
            else if (kind == "vec3")
            {
                float value[3] = {0.f, 0.f, 0.f};
                if (fields.contains(name) && fields[name].is_array() && fields[name].size() >= 3)
                {
                    value[0] = fields[name][0].get<float>();
                    value[1] = fields[name][1].get<float>();
                    value[2] = fields[name][2].get<float>();
                }
                if (ImGui::DragFloat3(name.c_str(), value, 0.01f))
                {
                    fields[name] = nlohmann::json::array({value[0], value[1], value[2]});
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    edited = true;
                }
            }
            else
            {
                float value = fields.value(name, 0.f);
                if (ImGui::DragFloat(name.c_str(), &value, 0.01f))
                {
                    fields[name] = value;
                }
                if (ImGui::IsItemDeactivatedAfterEdit())
                {
                    edited = true;
                }
            }
            if (!writable)
            {
                ImGui::EndDisabled();
                edited = false;
            }
            if (edited)
            {
                nlohmann::json body = nlohmann::json::object();
                int typeIndex = 0;
                const std::string behaviourType = behaviour.value("type", "");
                for (int earlier = 0; earlier < behaviourIndex; ++earlier)
                {
                    if (behaviours[static_cast<std::size_t>(earlier)].value("type", "") == behaviourType)
                    {
                        ++typeIndex;
                    }
                }
                body["type"] = "set_field";
                body["behaviour"] = behaviourType;
                body["index"] = typeIndex;
                body["field"] = name;
                body["value"] = fields[name];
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
                nlohmann::json response;
                std::string error;
                if (!request(body, response, error))
                {
                    status = error;
                }
                else if (response.contains("fields"))
                {
                    behaviour["fields"] = response["fields"];
                }
            }
            ImGui::PopID();
        }
    }

    void drawBehaviourList()
    {
        for (int i = 0; i < static_cast<int>(behaviours.size()); ++i)
        {
            nlohmann::json& behaviour = behaviours[static_cast<std::size_t>(i)];
            const std::string title = behaviour.value("type", "behaviour") + "##b" + std::to_string(i);
            if (ImGui::TreeNode(title.c_str()))
            {
                drawFields(behaviour, i);
                ImGui::TreePop();
            }
        }
    }

    void sendNode(const char* field, const nlohmann::json& value)
    {
        nlohmann::json body = nlohmann::json::object();
        body["type"] = "set_node";
        body["scene"] = selectedScene;
        body["path"] = selectedPath;
        body["nodeIndex"] = selectedNodeIndex;
        body[field] = value;
        nlohmann::json response;
        std::string error;
        if (!request(body, response, error))
        {
            status = error;
            return;
        }
        if (selected < 0 || selected >= static_cast<int>(nodes.size()))
        {
            return;
        }
        nlohmann::json& node = nodes[static_cast<std::size_t>(selected)];
        for (const char* key : {"active", "activeInHierarchy", "position", "rotation", "scale"})
        {
            if (response.contains(key))
            {
                node[key] = response[key];
            }
        }
    }

    static void readFloat3(const nlohmann::json& value, float out[3], float fallback)
    {
        out[0] = fallback;
        out[1] = fallback;
        out[2] = fallback;
        if (value.is_array() && value.size() >= 3 && value[0].is_number() && value[1].is_number() && value[2].is_number())
        {
            out[0] = value[0].get<float>();
            out[1] = value[1].get<float>();
            out[2] = value[2].get<float>();
        }
    }

    static void parentOf(const nlohmann::json& node, std::string& parentPath, int& parentIndex)
    {
        const std::string path = node.value("path", "");
        if (node.contains("parent"))
        {
            parentPath = node.value("parent", "");
            parentIndex = node.value("parentIndex", -1);
            return;
        }
        const auto slash = path.rfind('/');
        if (slash == std::string::npos)
        {
            parentPath.clear();
            parentIndex = -1;
            return;
        }
        parentPath = path.substr(0, slash);
        parentIndex = 0;
    }

    void drawGameHierarchy()
    {
        ImGui::TextUnformatted("Running game");
        ImGui::SameLine();
        if (ImGui::SmallButton("Disconnect"))
        {
            closeSocket();
            status = "Disconnected";
            nodes = nlohmann::json::array();
            behaviours = nlohmann::json::array();
            selected = -1;
            sessionSelected = false;
            return;
        }
        ImGui::Separator();
        if (ImGui::Selectable("(session)", sessionSelected))
        {
            sessionSelected = true;
            selected = -1;
            loadSelection();
        }

        std::vector<std::string> sceneOrder;
        std::unordered_map<std::string, std::vector<int>> rootsOf;
        std::unordered_map<std::string, std::vector<int>> childrenOf;
        for (int i = 0; i < static_cast<int>(nodes.size()); ++i)
        {
            const nlohmann::json& node = nodes[static_cast<std::size_t>(i)];
            const std::string scene = node.value("scene", "");
            if (rootsOf.find(scene) == rootsOf.end())
            {
                sceneOrder.push_back(scene);
                rootsOf.emplace(scene, std::vector<int>{});
            }
            std::string parentPath;
            int parentIndex = -1;
            parentOf(node, parentPath, parentIndex);
            if (parentIndex < 0)
            {
                rootsOf[scene].push_back(i);
                continue;
            }
            const std::string key = scene + "\n" + parentPath + "\n" + std::to_string(parentIndex);
            childrenOf[key].push_back(i);
        }

        const std::function<void(int)> drawOne = [&](int i) {
            const nlohmann::json& node = nodes[static_cast<std::size_t>(i)];
            const std::string scene = node.value("scene", "");
            const std::string path = node.value("path", "");
            const int index = node.value("index", 0);
            const std::string id = scene + "\n" + path + "\n" + std::to_string(index);
            const auto found = childrenOf.find(id);
            const bool hasChildren = found != childrenOf.end() && !found->second.empty();
            std::string label = node.value("name", "");
            if (label.empty())
            {
                label = path.empty() ? "(unnamed)" : path;
            }
            if (node.value("runtime", false))
            {
                label += " [runtime]";
            }
            if (!node.value("active", true))
            {
                label += " [off]";
            }
            label += "##" + id;
            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth;
            if (!hasChildren)
            {
                flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            }
            if (!sessionSelected && selected == i)
            {
                flags |= ImGuiTreeNodeFlags_Selected;
            }
            const bool dim = !node.value("activeInHierarchy", node.value("active", true));
            if (dim)
            {
                ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            }
            const bool open = ImGui::TreeNodeEx(label.c_str(), flags);
            if (dim)
            {
                ImGui::PopStyleColor();
            }
            if (ImGui::IsItemClicked())
            {
                sessionSelected = false;
                selected = i;
                selectedScene = scene;
                selectedPath = path;
                selectedNodeIndex = index;
                loadSelection();
            }
            if (open && hasChildren)
            {
                for (int child : found->second)
                {
                    drawOne(child);
                }
                ImGui::TreePop();
            }
        };

        const auto drawRoots = [&](const std::string& scene) {
            const auto roots = rootsOf.find(scene);
            if (roots == rootsOf.end())
            {
                return;
            }
            for (int root : roots->second)
            {
                drawOne(root);
            }
        };
        if (sceneOrder.size() > 1)
        {
            for (const std::string& scene : sceneOrder)
            {
                const std::string title = scene + "##world";
                if (ImGui::TreeNodeEx(title.c_str(), ImGuiTreeNodeFlags_DefaultOpen))
                {
                    drawRoots(scene);
                    ImGui::TreePop();
                }
            }
        }
        else if (!sceneOrder.empty())
        {
            drawRoots(sceneOrder.front());
        }
    }

    void drawGameInspector()
    {
        if (sessionSelected)
        {
            ImGui::TextUnformatted("Session");
            ImGui::Separator();
            drawBehaviourList();
            return;
        }
        if (selected < 0 || selected >= static_cast<int>(nodes.size()))
        {
            ImGui::TextUnformatted("Select a node in the running game.");
            return;
        }
        nlohmann::json& node = nodes[static_cast<std::size_t>(selected)];
        const std::string name = node.value("name", "");
        ImGui::TextUnformatted(name.empty() ? "(unnamed)" : name.c_str());
        bool active = node.value("active", true);
        if (ImGui::Checkbox("Active", &active))
        {
            node["active"] = active;
            sendNode("active", active);
        }
        float position[3];
        readFloat3(node.value("position", nlohmann::json::array()), position, 0.f);
        if (ImGui::DragFloat3("Position", position, 0.01f))
        {
            node["position"] = nlohmann::json::array({position[0], position[1], position[2]});
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            sendNode("position", node["position"]);
        }
        float rotation[3];
        readFloat3(node.value("rotation", nlohmann::json::array()), rotation, 0.f);
        if (ImGui::DragFloat3("Rotation", rotation, 0.25f))
        {
            node["rotation"] = nlohmann::json::array({rotation[0], rotation[1], rotation[2]});
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            sendNode("rotation", node["rotation"]);
        }
        float scale[3];
        readFloat3(node.value("scale", nlohmann::json::array()), scale, 1.f);
        if (ImGui::DragFloat3("Scale", scale, 0.01f))
        {
            node["scale"] = nlohmann::json::array({scale[0], scale[1], scale[2]});
        }
        if (ImGui::IsItemDeactivatedAfterEdit())
        {
            sendNode("scale", node["scale"]);
        }
        if (node.contains("objects") && node["objects"].is_array())
        {
            for (const nlohmann::json& object : node["objects"])
            {
                if (object.is_string())
                {
                    ImGui::TextUnformatted(object.get<std::string>().c_str());
                }
            }
        }
        ImGui::Separator();
        drawBehaviourList();
    }

    void tickGame()
    {
        // Every frame, whether the panel is shown or not: has the game answered after loading.
        if (awaitingGame)
        {
            pumpAwaitGame(std::chrono::steady_clock::now());
        }
        if (gameCameBack)
        {
            gameCameBack = false;
            nextPoll = 0.0;
            if (reloadQueued)
            {
                reloadQueued = false;
                const std::string queued = std::move(reloadQueuedScene);
                reloadQueuedScene.clear();
                reloadScene(queued);
            }
            else if (connected)
            {
                status = "Connected to 127.0.0.1:" + std::to_string(port);
            }
        }
        if (waitingForTextures)
        {
            TextureCompressReport textures;
            bool ok = false;
            if (takeTextureCompressionResult(kTextureCompressFromPlay, textures, ok))
            {
                waitingForTextures = false;
                // A texture that failed still loads as an image, so the game starts anyway.
                play(true);
            }
            return;
        }
        if (gameProcess && WaitForSingleObject(gameProcess, 0) != WAIT_TIMEOUT)
        {
            CloseHandle(gameProcess);
            gameProcess = nullptr;
            connectUntil = 0.0;
            if (!connected)
            {
                status = "Game exited";
            }
        }
        if (!gameProcess || connected || connectUntil <= 0.0)
        {
            return;
        }
        const double now = ImGui::GetTime();
        if (now >= connectUntil)
        {
            status = "Could not connect to 127.0.0.1:" + std::to_string(port);
            connectUntil = 0.0;
            return;
        }
        if (now < nextConnectTry)
        {
            return;
        }
        nextConnectTry = now + 0.25;
        connect(100);
        if (!connected)
        {
            status = "Starting game...";
        }
    }

    // texturesReady: the compressed copies were just brought up to date, do not check again.
    void play(bool texturesReady = false)
    {
        open = true;
        if (port < 1)
        {
            port = 1;
        }
        if (port > 65535)
        {
            port = 65535;
        }
        if (!mh::isProjectDirectory(mh::contentDir()))
        {
            status = "Play needs an open project";
            return;
        }
        if (connected)
        {
            return;
        }
        if (gameRunning())
        {
            connectUntil = ImGui::GetTime() + 20.0;
            nextConnectTry = ImGui::GetTime();
            status = "Starting game...";
            return;
        }
        connect(200);
        if (connected)
        {
            return;
        }

        const std::filesystem::path editorDir = BehaviourModule::editorExecutableDirectory();
        const std::filesystem::path gameDir = editorDir.parent_path().parent_path() / "Game" / editorDir.filename();
#if defined(_WIN32)
        const std::filesystem::path exe = gameDir / "Game.exe";
#else
        const std::filesystem::path exe = gameDir / "Game";
#endif
        std::error_code ec;
        if (editorDir.empty() || !std::filesystem::is_regular_file(exe, ec))
        {
            status = "Game.exe was not found. Build the Game target first.";
            return;
        }

        // The game loads the compressed copies it finds. Bring them up to date first, so a
        // texture edited since the last run is not shown from an old copy or left uncompressed.
        if (!texturesReady && projectWantsTextureCompression(mh::contentDir()))
        {
            // On a worker thread, so the editor draws its progress. tickGame starts the game
            // when the run ends.
            if (startTextureCompression(mh::contentDir(), kTextureCompressFromPlay))
            {
                waitingForTextures = true;
                status = "Compressing textures...";
            }
            else
            {
                status = "A texture compression is already running. Press Play again when it ends.";
            }
            return;
        }

#if defined(__linux__) || defined(__APPLE__)
        const pid_t child = fork();
        if (child < 0)
        {
            status = "Could not start the game";
            return;
        }
        if (child == 0)
        {
            const std::string portText = std::to_string(port);
            const std::string project = mh::contentDir().string();
            if (chdir(gameDir.c_str()) != 0)
            {
                _exit(126);
            }
            execl(exe.c_str(), exe.c_str(), "--debug-port", portText.c_str(), project.c_str(), static_cast<char*>(nullptr));
            _exit(127);
        }
        gameProcess = reinterpret_cast<HANDLE>(static_cast<std::intptr_t>(child));
#else
        const std::wstring command = L"\"" + exe.wstring() + L"\" --debug-port " + std::to_wstring(port) + L" \""
            + mh::contentDir().wstring() + L"\"";
        std::vector<wchar_t> buffer(command.begin(), command.end());
        buffer.push_back(L'\0');
        STARTUPINFOW startup{};
        startup.cb = sizeof(startup);
        PROCESS_INFORMATION info{};
        const BOOL started = CreateProcessW(
            nullptr,
            buffer.data(),
            nullptr,
            nullptr,
            FALSE,
            CREATE_NEW_CONSOLE,
            nullptr,
            gameDir.wstring().c_str(),
            &startup,
            &info);
        if (!started)
        {
            status = "Could not start Game.exe";
            return;
        }
        CloseHandle(info.hThread);
        gameProcess = info.hProcess;
#endif
        connectUntil = ImGui::GetTime() + 20.0;
        nextConnectTry = ImGui::GetTime() + 0.3;
        status = "Starting game...";
    }

    void stopGame()
    {
        connectUntil = 0.0;
        closeSocket();
        runState.clear();
        nodes = nlohmann::json::array();
        behaviours = nlohmann::json::array();
        selected = -1;
        sessionSelected = false;
        if (gameProcess)
        {
            TerminateProcess(gameProcess, 1);
            CloseHandle(gameProcess);
            gameProcess = nullptr;
        }
        status = "Game stopped";
    }

    void releaseGameProcess()
    {
        if (gameProcess)
        {
            CloseHandle(gameProcess);
            gameProcess = nullptr;
        }
    }
};

Client& client()
{
    static Client instance;
    return instance;
}
#endif

} // namespace

void drawRemoteDebugMenuItem()
{
#if MH_REMOTE_DEBUG
    ImGui::MenuItem("Remote debugger", nullptr, &client().open);
#endif
}

void drawRemoteDebugWindow()
{
#if MH_REMOTE_DEBUG
    Client& remote = client();
    if (!remote.open)
    {
        return;
    }
    if (!ImGui::Begin("Remote debugger", &remote.open))
    {
        ImGui::End();
        return;
    }
    ImGui::TextUnformatted("127.0.0.1");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(80.f);
    ImGui::InputInt("##debugPort", &remote.port);
    if (remote.port < 1)
    {
        remote.port = 1;
    }
    if (remote.port > 65535)
    {
        remote.port = 65535;
    }
    ImGui::SameLine();
    drawRemoteDebugPlayControls();
    ImGui::SameLine();
    if (!remote.connected)
    {
        if (ImGui::Button("Connect"))
        {
            remote.connect(1000);
        }
    }
    else if (ImGui::Button("Disconnect"))
    {
        remote.closeSocket();
        remote.status = "Disconnected";
    }
    if (!remote.runState.empty())
    {
        ImGui::TextUnformatted(remote.runState.c_str());
        ImGui::SameLine();
    }
    ImGui::TextUnformatted(remote.status.c_str());
    ImGui::BeginDisabled(!remote.connected);
    if (ImGui::Button("Pause"))
    {
        remote.sendControl("pause");
    }
    ImGui::SameLine();
    if (ImGui::Button("Resume"))
    {
        remote.sendControl("resume");
    }
    ImGui::SameLine();
    if (ImGui::Button("Step"))
    {
        remote.sendControl("step");
    }
    ImGui::SameLine();
    if (ImGui::Button("Refresh"))
    {
        remote.refreshNodes();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload behaviours"))
    {
        remote.reloadBehaviours();
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload scene"))
    {
        remote.reloadScene("");
    }
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("The game reads the scene it shows again from its file, and starts it over.");
    }
    ImGui::EndDisabled();
    ImGui::Checkbox("Live preview: reload the game's scene when it is saved", &remote.livePreview);
    if (ImGui::IsItemHovered())
    {
        ImGui::SetTooltip("Each save of the scene (Ctrl+S, save_scene) makes the running game load that scene again,\n"
                          "so what was changed in the editor is on the game's window a moment later.");
    }
    if (remote.connected)
    {
        ImGui::TextUnformatted("Hierarchy and Inspector show the running game.");
        ImGui::TextWrapped(
            "Reload behaviours does not compile. Use Reload in the Behaviours panel first. It runs onStart again and resets runtime state.");
    }

    if (ImGui::CollapsingHeader("Stats", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::BeginChild("##debugStats", ImVec2(0.f, 140.f), true);
        ImGui::TextUnformatted(remote.stats.c_str());
        ImGui::EndChild();
    }
    if (remote.connected && ImGui::CollapsingHeader("Frame", ImGuiTreeNodeFlags_DefaultOpen))
    {
        const nlohmann::json& frame = remote.frame;
        ImGui::Text("Renderer: %s", frame.value("renderer", "").c_str());
        std::string order;
        if (frame.contains("passes") && frame["passes"].is_array())
        {
            for (const nlohmann::json& pass : frame["passes"])
            {
                if (!pass.is_string())
                {
                    continue;
                }
                if (!order.empty())
                {
                    order += " > ";
                }
                order += pass.get<std::string>();
            }
        }
        if (!order.empty())
        {
            ImGui::TextWrapped("%s", order.c_str());
        }
        if (!frame.value("timestamps", false))
        {
            ImGui::TextUnformatted("GPU times are recorded on Vulkan.");
        }
        else if (frame.contains("gpu") && frame["gpu"].is_array())
        {
            float maxMs = 0.01f;
            for (const nlohmann::json& bucket : frame["gpu"])
            {
                const float ms = bucket.value("ms", 0.f);
                if (ms > maxMs)
                {
                    maxMs = ms;
                }
            }
            for (const nlohmann::json& bucket : frame["gpu"])
            {
                const float ms = bucket.value("ms", 0.f);
                const std::string name = bucket.value("name", "");
                char overlay[96];
                std::snprintf(overlay, sizeof(overlay), "%s  %.2f ms", name.c_str(), static_cast<double>(ms));
                ImGui::ProgressBar(ms / maxMs, ImVec2(-1.f, 0.f), overlay);
            }
        }
        ImGui::Text(
            "opaque %d   shadow %d   transparent %d   ui %d   pass %d",
            frame.value("drawsOpaque", 0),
            frame.value("drawsShadow", 0),
            frame.value("drawsTransparent", 0),
            frame.value("drawsUi", 0),
            frame.value("drawsPass", 0));
        bool gbuffer = frame.value("gbuffer", false);
        if (ImGui::Checkbox("G-buffer", &gbuffer))
        {
            remote.sendFrame("gbuffer", gbuffer);
        }
        ImGui::SameLine();
        bool overdraw = remote.frame.value("overdraw", false);
        if (ImGui::Checkbox("Overdraw", &overdraw))
        {
            remote.sendFrame("overdraw", overdraw);
        }
        ImGui::TextUnformatted("The game window shows that view.");
    }
    if (remote.connected && ImGui::CollapsingHeader("Replay", ImGuiTreeNodeFlags_DefaultOpen))
    {
        if (ImGui::Button("Record"))
        {
            remote.sendReplay("record");
        }
        ImGui::SameLine();
        if (ImGui::Button("Stop"))
        {
            remote.sendReplay("stop");
        }
        ImGui::SameLine();
        if (ImGui::Button("Play"))
        {
            remote.sendReplay("play");
        }
        const std::string mode = remote.replay.value("mode", "idle");
        ImGui::Text(
            "%s   frame %d / %d / %d%s",
            mode.c_str(),
            remote.replay.value("frame", 0),
            remote.replay.value("count", 0),
            remote.replay.value("cap", 3600),
            remote.replay.value("capped", false) ? "   full" : "");
        ImGui::TextWrapped(
            "Record and Play reload the startup scene. Each taped frame is one 1/60 s step. Play ignores the device. Physics uses one thread for the tape. A full tape stops at 3600 frames.");
    }
    if (ImGui::CollapsingHeader("Log", ImGuiTreeNodeFlags_DefaultOpen))
    {
        ImGui::BeginChild("##debugLog", ImVec2(0.f, 140.f), true);
        ImGui::TextUnformatted(remote.logText.c_str());
        if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        {
            ImGui::SetScrollHereY(1.f);
        }
        ImGui::EndChild();
    }
    remote.poll(false);
    ImGui::End();
#else
    (void)0;
#endif
}

void shutdownRemoteDebug()
{
#if MH_REMOTE_DEBUG
    client().closeSocket();
    client().releaseGameProcess();
#endif
}

void drawRemoteDebugPlayControls()
{
#if MH_REMOTE_DEBUG
    Client& remote = client();
    remote.tickGame();
    ImGui::BeginDisabled(remote.connected || remote.waitingForTextures);
    if (ImGui::Button("Play"))
    {
        remote.play();
    }
    ImGui::EndDisabled();
    if (remote.waitingForTextures)
    {
        // A small bar beside the button. The editor also opens a window when it takes long.
        const TextureCompressProgress compressing = textureCompressionProgress();
        ImGui::SameLine();
        ImGui::ProgressBar(compressing.fraction, ImVec2(120.f, 0.f), "textures");
    }
    if (remote.gameRunning())
    {
        ImGui::SameLine();
        if (ImGui::Button("Stop"))
        {
            remote.stopGame();
        }
    }
#endif
}

bool remoteDebugShowsGameScene()
{
#if MH_REMOTE_DEBUG
    return client().connected;
#else
    return false;
#endif
}

void drawRemoteGameHierarchy()
{
#if MH_REMOTE_DEBUG
    client().drawGameHierarchy();
#endif
}

void drawRemoteGameInspector()
{
#if MH_REMOTE_DEBUG
    client().drawGameInspector();
#endif
}

bool& remoteDebugLivePreview()
{
#if MH_REMOTE_DEBUG
    return client().livePreview;
#else
    static bool off = false;
    off = false;
    return off;
#endif
}

bool remoteDebugReloadScene(const std::string& sceneFile)
{
#if MH_REMOTE_DEBUG
    Client& remote = client();
    return remote.connected && remote.reloadScene(sceneFile);
#else
    (void)sceneFile;
    return false;
#endif
}

nlohmann::json remoteDebugState()
{
#if MH_REMOTE_DEBUG
    Client& remote = client();
    const bool running = remote.gameRunning();
    return {{"supported", true},
            {"livePreview", remote.livePreview},
            {"connected", remote.connected},
            {"loading", remote.connected && remote.awaitingGame},
            {"startedByEditor", running},
            {"starting", !remote.connected && (remote.waitingForTextures || remote.connectUntil > 0.0)},
            {"port", remote.port},
            {"status", remote.status},
            {"runState", remote.runState}};
#else
    return {{"supported", false}, {"connected", false}, {"loading", false}, {"startedByEditor", false}, {"starting", false}};
#endif
}

void remoteDebugPlay(int port)
{
#if MH_REMOTE_DEBUG
    Client& remote = client();
    if (port > 0 && !remote.connected && !remote.gameRunning())
    {
        remote.port = port;
    }
    if (!remote.waitingForTextures)
    {
        remote.play();
    }
#else
    (void)port;
#endif
}

void remoteDebugStop()
{
#if MH_REMOTE_DEBUG
    client().stopGame();
#endif
}

bool remoteDebugRequest(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs)
{
#if MH_REMOTE_DEBUG
    Client& remote = client();
    if (!remote.connected)
    {
        error = "game_not_connected";
        return false;
    }
    return remote.request(body, response, error, timeoutMs);
#else
    (void)body;
    (void)response;
    (void)timeoutMs;
    error = "game_not_connected";
    return false;
#endif
}
