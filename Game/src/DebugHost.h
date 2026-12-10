#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

// Loopback JSON host for a game started with --debug-port.
// The listen thread accepts 127.0.0.1 only. flush() runs the handler on the game thread.
class DebugHost
{
public:
    using Handler = std::function<nlohmann::json(const nlohmann::json& request)>;

    DebugHost() = default;
    ~DebugHost();

    DebugHost(const DebugHost&) = delete;
    DebugHost& operator=(const DebugHost&) = delete;

    bool start(unsigned short port, std::string& error);
    void stop();
    bool listening() const { return m_listening.load(); }
    unsigned short port() const { return m_port; }
    void flush(const Handler& handler);

    // A handler result with {"defer": true} stays unanswered.
    // completeDeferred finishes that one request. stop() finishes it too.
    bool hasDeferred();
    void completeDeferred(nlohmann::json response);

private:
    struct Pending
    {
        nlohmann::json request;
        nlohmann::json response;
        bool done = false;
        std::atomic<bool> cancelled{false};
        std::mutex mutex;
        std::condition_variable cv;
    };

    void listenLoop();
    void serveClient(std::uint64_t clientSocket);
    bool enqueueAndWait(const nlohmann::json& request, nlohmann::json& responseOut, std::string& error);

    std::atomic<bool> m_listening{false};
    std::atomic<bool> m_stop{false};
    unsigned short m_port = 0;
    std::uint64_t m_listenSocket = static_cast<std::uint64_t>(-1);
    std::thread m_thread;
    std::mutex m_queueMutex;
    std::deque<std::shared_ptr<Pending>> m_queue;
    std::shared_ptr<Pending> m_deferred;
};
