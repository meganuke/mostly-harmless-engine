#pragma once

#include <nlohmann/json.hpp>

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <deque>
#include <string>
#include <thread>

// Loopback JSON command host for the Editor MCP sidecar.
// Listener thread accepts TCP on 127.0.0.1 only; mutations run on the main
// thread via flush() (call at end of Editor::onUpdate).
class McpHost
{
public:
    using Handler = std::function<nlohmann::json(const nlohmann::json& request)>;

    McpHost() = default;
    ~McpHost();

    McpHost(const McpHost&) = delete;
    McpHost& operator=(const McpHost&) = delete;

    // Listens on 127.0.0.1:port, for this editor alone. False, with why, when it listens
    // already or the port cannot be had: "port N is in use by another program" when
    // another editor, or anything else, has it.
    bool start(unsigned short port, std::string& error);
    void stop();

    bool listening() const { return m_listening.load(); }
    unsigned short port() const { return m_port; }

    // Drain pending requests on the main thread.
    void flush(const Handler& handler);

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
    void serveClient(unsigned long long clientSocket);
    bool enqueueAndWait(const nlohmann::json& request, nlohmann::json& responseOut, std::string& error);

    std::atomic<bool> m_listening{false};
    std::atomic<bool> m_stop{false};
    unsigned short m_port = 1313;
    unsigned long long m_listenSocket = static_cast<unsigned long long>(-1);
    std::thread m_thread;

    std::mutex m_queueMutex;
    std::deque<std::shared_ptr<Pending>> m_queue;
};
