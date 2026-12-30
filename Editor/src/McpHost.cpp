#include "McpHost.h"

#include "MostlyHarmless/Log.h"

#include <chrono>
#include <cstddef>
#include <cstring>
#include <string>
#include <utility>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
using SocketHandle = SOCKET;
static constexpr SocketHandle kInvalidSocket = INVALID_SOCKET;
static int closeSocket(SocketHandle s)
{
    return closesocket(s);
}
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using SocketHandle = int;
static constexpr SocketHandle kInvalidSocket = -1;
static int closeSocket(SocketHandle s)
{
    return ::close(s);
}
#endif

namespace
{
#if defined(_WIN32)
struct WinsockLifetime
{
    WinsockLifetime()
    {
        WSADATA data{};
        m_ok = (WSAStartup(MAKEWORD(2, 2), &data) == 0);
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
#endif

bool setNonBlocking(SocketHandle socket)
{
#if defined(_WIN32)
    u_long mode = 1;
    return ioctlsocket(socket, FIONBIO, &mode) == 0;
#else
    const int flags = fcntl(socket, F_GETFL, 0);
    if (flags < 0)
    {
        return false;
    }
    return fcntl(socket, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

// A client that left before its response was sent must not end the editor with SIGPIPE.
#if defined(__linux__)
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
// Windows has no such signal. macOS has no such flag for send: the socket is told (SO_NOSIGPIPE).
constexpr int kSendFlags = 0;
#endif

// True when the last send stopped only because the system's buffer is full.
bool sendWouldBlock()
{
#if defined(_WIN32)
    return WSAGetLastError() == WSAEWOULDBLOCK;
#else
    return errno == EWOULDBLOCK || errno == EAGAIN || errno == EINTR;
#endif
}

// Sends all of it. The socket of a client can be non-blocking (on macOS it takes that from the
// listening one), and then a long response goes out in parts, as the client reads it. False when
// the client left, when it read nothing for kSendStall, or when the host is stopping.
bool sendAll(SocketHandle socket, const char* data, int length, const std::atomic<bool>& stop)
{
    constexpr auto kSendStall = std::chrono::seconds(10);
    auto lastProgress = std::chrono::steady_clock::now();
    int sent = 0;
    while (sent < length)
    {
        const int n = static_cast<int>(::send(socket, data + sent, length - sent, kSendFlags));
        if (n > 0)
        {
            sent += n;
            lastProgress = std::chrono::steady_clock::now();
            continue;
        }
        if (n == 0 || !sendWouldBlock() || stop.load())
        {
            return false;
        }
        if (std::chrono::steady_clock::now() - lastProgress > kSendStall)
        {
            mh::logError("MCP client stopped reading a response of %d bytes; disconnecting", length);
            return false;
        }

        fd_set writeSet;
        FD_ZERO(&writeSet);
        FD_SET(socket, &writeSet);
        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 200000;
#if defined(_WIN32)
        ::select(0, nullptr, &writeSet, nullptr, &timeout);
#else
        ::select(socket + 1, nullptr, &writeSet, nullptr, &timeout);
#endif
    }
    return true;
}

nlohmann::json makeError(const nlohmann::json& request, const std::string& message)
{
    nlohmann::json out = nlohmann::json::object();
    if (request.contains("id"))
    {
        out["id"] = request["id"];
    }
    out["status"] = "error";
    out["message"] = message;
    return out;
}
} // namespace

McpHost::~McpHost()
{
    stop();
}

bool McpHost::start(unsigned short port, std::string& error)
{
    if (m_listening.load())
    {
        error = "MCP already listening";
        return false;
    }

#if defined(_WIN32)
    if (!winsockLifetime().m_ok)
    {
        error = "WSAStartup failed";
        return false;
    }
#endif

    const SocketHandle listenSocket = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listenSocket == kInvalidSocket)
    {
        error = "socket() failed";
        return false;
    }

    int yes = 1;
    ::setsockopt(
        listenSocket, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
#if defined(__APPLE__)
    // The sockets of the clients take this from the listening one (see kSendFlags).
    ::setsockopt(listenSocket, SOL_SOCKET, SO_NOSIGPIPE, &yes, sizeof(yes));
#endif

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (::inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr) != 1)
    {
        closeSocket(listenSocket);
        error = "inet_pton(127.0.0.1) failed";
        return false;
    }

    if (::bind(listenSocket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0)
    {
        closeSocket(listenSocket);
        error = "bind(127.0.0.1:" + std::to_string(port) + ") failed";
        return false;
    }

    if (::listen(listenSocket, 4) != 0)
    {
        closeSocket(listenSocket);
        error = "listen() failed";
        return false;
    }

    if (!setNonBlocking(listenSocket))
    {
        closeSocket(listenSocket);
        error = "setNonBlocking failed";
        return false;
    }

    m_listenSocket = static_cast<unsigned long long>(listenSocket);
    m_port = port;
    m_stop.store(false);
    m_listening.store(true);
    m_thread = std::thread([this]() { listenLoop(); });
    mh::logInfo("MCP listening on 127.0.0.1:%u", static_cast<unsigned>(port));
    return true;
}

void McpHost::stop()
{
    const bool wasListening = m_listening.exchange(false);
    m_stop.store(true);

    if (m_listenSocket != static_cast<unsigned long long>(-1))
    {
        closeSocket(static_cast<SocketHandle>(m_listenSocket));
        m_listenSocket = static_cast<unsigned long long>(-1);
    }

    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        while (!m_queue.empty())
        {
            auto pending = m_queue.front();
            m_queue.pop_front();
            {
                std::lock_guard<std::mutex> pendingLock(pending->mutex);
                pending->response = makeError(pending->request, "mcp_stopped");
                pending->done = true;
            }
            pending->cv.notify_all();
        }
    }

    if (m_thread.joinable())
    {
        m_thread.join();
    }

    if (wasListening)
    {
        mh::logInfo("MCP stopped");
    }
}

void McpHost::flush(const Handler& handler)
{
    if (!handler)
    {
        return;
    }

    for (;;)
    {
        std::shared_ptr<Pending> pending;
        {
            std::lock_guard<std::mutex> lock(m_queueMutex);
            if (m_queue.empty())
            {
                break;
            }
            pending = m_queue.front();
            m_queue.pop_front();
            // Same lock as timeout erase/cancel — if cancelled, never mutate.
            if (pending->cancelled.load())
            {
                pending.reset();
            }
        }
        if (!pending)
        {
            continue;
        }

        nlohmann::json response;
        try
        {
            response = handler(pending->request);
            if (!response.contains("status"))
            {
                response["status"] = "ok";
            }
            if (pending->request.contains("id") && !response.contains("id"))
            {
                response["id"] = pending->request["id"];
            }
        }
        catch (const std::exception& ex)
        {
            response = makeError(pending->request, ex.what());
        }
        catch (...)
        {
            response = makeError(pending->request, "internal_error");
        }

        {
            std::lock_guard<std::mutex> pendingLock(pending->mutex);
            pending->response = std::move(response);
            pending->done = true;
        }
        pending->cv.notify_all();
    }
}

void McpHost::listenLoop()
{
    const SocketHandle listenSocket = static_cast<SocketHandle>(m_listenSocket);
    while (!m_stop.load())
    {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(listenSocket, &readSet);
        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 200000;
#if defined(_WIN32)
        const int ready = ::select(0, &readSet, nullptr, nullptr, &timeout);
#else
        const int ready = ::select(listenSocket + 1, &readSet, nullptr, nullptr, &timeout);
#endif
        if (ready <= 0)
        {
            continue;
        }

        sockaddr_in clientAddr{};
#if defined(_WIN32)
        int addrLen = sizeof(clientAddr);
#else
        socklen_t addrLen = sizeof(clientAddr);
#endif
        const SocketHandle client =
            ::accept(listenSocket, reinterpret_cast<sockaddr*>(&clientAddr), &addrLen);
        if (client == kInvalidSocket)
        {
            continue;
        }

        char addrBuf[INET_ADDRSTRLEN] = {};
        ::inet_ntop(AF_INET, &clientAddr.sin_addr, addrBuf, sizeof(addrBuf));
        if (std::strcmp(addrBuf, "127.0.0.1") != 0)
        {
            mh::logError("MCP refused non-loopback client %s", addrBuf);
            closeSocket(client);
            continue;
        }

        serveClient(static_cast<unsigned long long>(client));
        closeSocket(client);
    }
}

void McpHost::serveClient(unsigned long long clientSocketRaw)
{
    const SocketHandle client = static_cast<SocketHandle>(clientSocketRaw);
    std::string buffer;
    char chunk[2048];

    while (!m_stop.load())
    {
        fd_set readSet;
        FD_ZERO(&readSet);
        FD_SET(client, &readSet);
        timeval timeout{};
        timeout.tv_sec = 0;
        timeout.tv_usec = 200000;
#if defined(_WIN32)
        const int ready = ::select(0, &readSet, nullptr, nullptr, &timeout);
#else
        const int ready = ::select(client + 1, &readSet, nullptr, nullptr, &timeout);
#endif
        if (ready < 0)
        {
            break;
        }
        if (ready == 0)
        {
            continue;
        }

        const int n = static_cast<int>(::recv(client, chunk, sizeof(chunk), 0));
        if (n <= 0)
        {
            break;
        }
        buffer.append(chunk, chunk + n);
        // Cap newline framing buffer (1–4 MiB). Oversize → disconnect.
        constexpr std::size_t kMaxReadBuffer = 4u * 1024u * 1024u;
        if (buffer.size() > kMaxReadBuffer)
        {
            mh::logError("MCP client read buffer exceeded %zu bytes; disconnecting", kMaxReadBuffer);
            return;
        }

        for (;;)
        {
            const auto newline = buffer.find('\n');
            if (newline == std::string::npos)
            {
                break;
            }
            std::string line = buffer.substr(0, newline);
            buffer.erase(0, newline + 1);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            if (line.empty())
            {
                continue;
            }

            nlohmann::json request;
            nlohmann::json response;
            try
            {
                request = nlohmann::json::parse(line);
            }
            catch (const std::exception& ex)
            {
                response = nlohmann::json{
                    {"status", "error"},
                    {"message", std::string("bad_json: ") + ex.what()},
                };
                const std::string out = response.dump() + "\n";
                if (!sendAll(client, out.data(), static_cast<int>(out.size()), m_stop))
                {
                    return;
                }
                continue;
            }

            std::string waitError;
            if (!enqueueAndWait(request, response, waitError))
            {
                response = makeError(request, waitError.empty() ? "not_connected" : waitError);
            }

            const std::string out = response.dump() + "\n";
            if (!sendAll(client, out.data(), static_cast<int>(out.size()), m_stop))
            {
                return;
            }
        }
    }
}

bool McpHost::enqueueAndWait(
    const nlohmann::json& request, nlohmann::json& responseOut, std::string& error)
{
    if (!m_listening.load() || m_stop.load())
    {
        error = "not_connected";
        return false;
    }

    auto pending = std::make_shared<Pending>();
    pending->request = request;

    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        m_queue.push_back(pending);
    }

    // Keep slightly under sidecar DEFAULT_CALL_TIMEOUT_S (8s) in client.py — see docs/editor-mcp.md.
    // import_asset / import_texture cook on this wait. Their sidecar timeout is 130s.
    auto kWaitTimeout = std::chrono::seconds(7);
    if (request.contains("type") && request["type"].is_string())
    {
        const std::string command = request["type"].get<std::string>();
        if (command == "import_asset" || command == "import_texture" || command == "reimport_asset" ||
            command == "set_mesh_virtual")
        {
            kWaitTimeout = std::chrono::seconds(120);
        }
        else if (command == "create_nodes" || command == "set_terrain")
        {
            // A large interior; a terrain's grid made again, or many touches of a brush.
            kWaitTimeout = std::chrono::seconds(60);
        }
        else if (command == "game_command")
        {
            // The game answers a screenshot after its present, and a reload after loading the DLL.
            kWaitTimeout = std::chrono::seconds(35);
        }
        else if (command == "reload_behaviours")
        {
            // The open project's behaviour solution. The handler blocks until it exits.
            kWaitTimeout = std::chrono::seconds(300);
        }
    }
    std::unique_lock<std::mutex> pendingLock(pending->mutex);
    const bool ok =
        pending->cv.wait_for(pendingLock, kWaitTimeout, [&]() { return pending->done; });
    if (ok)
    {
        responseOut = pending->response;
        return true;
    }

    // Timeout: release pending lock before taking m_queueMutex (flush order is queue then pending).
    pendingLock.unlock();

    bool erased = false;
    {
        std::lock_guard<std::mutex> lock(m_queueMutex);
        for (auto it = m_queue.begin(); it != m_queue.end(); ++it)
        {
            if (*it == pending)
            {
                m_queue.erase(it);
                erased = true;
                break;
            }
        }
        // Cancel only when still queued so flush will not mutate after client timeout.
        if (erased)
        {
            pending->cancelled = true;
        }
    }

    if (!erased)
    {
        // Flush already popped — wait for the in-flight handler; do not synthesize timeout.
        std::unique_lock<std::mutex> plock(pending->mutex);
        pending->cv.wait(plock, [&]() { return pending->done; });
        responseOut = pending->response;
        return true;
    }

    {
        std::lock_guard<std::mutex> plock(pending->mutex);
        if (!pending->done)
        {
            pending->response = makeError(request, "editor_timeout");
            pending->done = true;
        }
        else
        {
            // Completed under the queue lock race — prefer the real response.
            responseOut = pending->response;
            return true;
        }
    }
    pending->cv.notify_all();

    error = "editor_timeout";
    return false;
}
