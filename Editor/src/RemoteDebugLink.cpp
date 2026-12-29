#include "RemoteDebugLink.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>

namespace
{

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

bool networkReady()
{
    static WinsockLifetime lifetime;
    return lifetime.m_ok;
}

bool setNonBlocking(SOCKET socket)
{
    u_long mode = 1;
    return ioctlsocket(socket, FIONBIO, &mode) == 0;
}

int lastSocketError()
{
    return WSAGetLastError();
}

bool wouldBlock(int code)
{
    return code == WSAEWOULDBLOCK;
}

bool connecting(int code)
{
    return code == WSAEWOULDBLOCK || code == WSAEINPROGRESS || code == WSAEINVAL;
}
#else
// The names the code below was written with, over what Linux and macOS have: a socket is a
// file descriptor.
using SOCKET = int;
constexpr SOCKET INVALID_SOCKET = -1;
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

bool networkReady()
{
    return true;
}

bool setNonBlocking(SOCKET socket)
{
    const int flags = fcntl(socket, F_GETFL, 0);
    return flags >= 0 && fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
}

int lastSocketError()
{
    return errno;
}

bool wouldBlock(int code)
{
    return code == EWOULDBLOCK || code == EAGAIN || code == EINTR;
}

bool connecting(int code)
{
    return code == EWOULDBLOCK || code == EINPROGRESS || code == EINVAL;
}
#endif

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

SOCKET handleOf(std::intptr_t kept)
{
    return static_cast<SOCKET>(kept);
}

// What the game's port says of a command its game did not take in the few seconds it waits.
bool saysGameBusy(const nlohmann::json& answer)
{
    return answer.is_object() && answer.contains("message") && answer["message"].is_string() &&
           answer["message"].get<std::string>() == "debug_timeout";
}

} // namespace

RemoteDebugLink::~RemoteDebugLink()
{
    closeSocket();
}

void RemoteDebugLink::closeSocket()
{
    if (m_socket != kNoSocket)
    {
        closesocket(handleOf(m_socket));
        m_socket = kNoSocket;
    }
    connected = false;
    awaitingGame = false;
    gameBusy = false;
    awaitBuffer.clear();
    gameCameBack = false;
    reloadQueued = false;
    reloadQueuedScene.clear();
}

// False when the line could not be sent whole by the deadline.
bool RemoteDebugLink::sendLine(const std::string& line, std::chrono::steady_clock::time_point deadline)
{
    const SOCKET socket = handleOf(m_socket);
    int sent = 0;
    while (sent < static_cast<int>(line.size()))
    {
        if (std::chrono::steady_clock::now() > deadline)
        {
            return false;
        }
        const int n = static_cast<int>(::send(socket, line.data() + sent, static_cast<int>(line.size()) - sent, kSendFlags));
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

void RemoteDebugLink::beginAwaitGame()
{
    if (m_socket == kNoSocket)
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

bool RemoteDebugLink::pumpAwaitGame(std::chrono::steady_clock::time_point deadline)
{
    while (awaitingGame && m_socket != kNoSocket)
    {
        const SOCKET socket = handleOf(m_socket);
        // A line that came whole with what was read before is taken first.
        std::size_t end = awaitBuffer.find('\n');
        if (end == std::string::npos)
        {
            char chunk[2048];
            const int n = static_cast<int>(::recv(socket, chunk, sizeof(chunk), 0));
            if (n > 0)
            {
                awaitBuffer.append(chunk, chunk + n);
                continue;
            }
            const int code = n < 0 ? lastSocketError() : 0;
            if (!(n < 0 && wouldBlock(code)))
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
            continue;
        }
        const nlohmann::json answer = nlohmann::json::parse(awaitBuffer.substr(0, end), nullptr, false);
        awaitingGame = false;
        awaitBuffer.clear();
        // The game's port gives up on a command its game has not taken in a few seconds, and
        // says so: the game is still busy. Asked again.
        if (saysGameBusy(answer))
        {
            beginAwaitGame();
            continue;
        }
        gameBusy = false;
        gameCameBack = true;
        return true;
    }
    return !awaitingGame && m_socket != kNoSocket;
}

bool RemoteDebugLink::request(const nlohmann::json& body, nlohmann::json& response, std::string& error, int timeoutMs)
{
    return exchange(body, response, error, timeoutMs, true);
}

bool RemoteDebugLink::exchange(
    const nlohmann::json& body,
    nlohmann::json& response,
    std::string& error,
    int timeoutMs,
    bool keepOnTimeout)
{
    if (m_socket == kNoSocket)
    {
        error = "not_connected";
        return false;
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    if (awaitingGame && !pumpAwaitGame(deadline))
    {
        // Still not answering: the connection stays, with the answer that is waited for to come.
        error = m_socket == kNoSocket ? "not_connected" : "game_loading";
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

    const SOCKET socket = handleOf(m_socket);
    std::string buffer;
    char chunk[2048];
    while (buffer.find('\n') == std::string::npos)
    {
        if (std::chrono::steady_clock::now() > deadline)
        {
            error = "debug_timeout";
            if (!keepOnTimeout)
            {
                closeSocket();
                return false;
            }
            // The game is busy with something of its own, such as loading its next scene.
            // The request is with it and its answer comes when it is back: waited for from
            // here on as the one after a reload is, with what has come of it so far.
            awaitingGame = true;
            gameBusy = true;
            awaitBuffer = buffer;
            gameCameBack = false;
            return false;
        }
        const int n = static_cast<int>(::recv(socket, chunk, sizeof(chunk), 0));
        if (n > 0)
        {
            buffer.append(chunk, chunk + n);
            continue;
        }
        if (n == 0 || !wouldBlock(lastSocketError()))
        {
            // The game closed its end, or is gone.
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

bool RemoteDebugLink::connectTo(int port, int timeoutMs)
{
    closeSocket();
    if (!networkReady())
    {
        status = "WSAStartup failed";
        return false;
    }
    if (port < 1 || port > 65535)
    {
        status = "Port is 1 to 65535";
        return false;
    }
    const SOCKET socket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (socket == INVALID_SOCKET)
    {
        status = "socket() failed";
        return false;
    }
    m_socket = static_cast<std::intptr_t>(socket);
    if (!setNonBlocking(socket))
    {
        closeSocket();
        status = "socket() failed";
        return false;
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
        const std::string nobody = "Could not connect to 127.0.0.1:" + std::to_string(port);
        if (!connecting(lastSocketError()) || !waitSocket(socket, true, timeoutMs))
        {
            closeSocket();
            status = nobody;
            return false;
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
            status = nobody;
            return false;
        }
    }
    connected = true;
    status = "Connected to 127.0.0.1:" + std::to_string(port);
    // A game that takes this connection and answers nothing is not one to stay with: it is
    // still starting, and the panel tries again.
    nlohmann::json response;
    std::string error;
    if (!exchange({{"type", "ping"}}, response, error, 750, false))
    {
        status = error;
        return false;
    }
    return true;
}
