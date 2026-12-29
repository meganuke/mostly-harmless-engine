#pragma once

#include <atomic>
#include <cstddef>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

// A program started with its standard input, output and error as pipes this side holds: what
// the editor needs to talk to a coding agent. Nothing here knows what is said over the pipes.
//
// Threads: one thread may read the output, another the error stream, and a third write and
// close the input, all at once. start, kill and close belong to the thread that owns the
// object. kill ends the reads and the write that wait; close comes after those threads are
// done with the object.
class AgentProcess
{
public:
    struct Launch
    {
        // A path, or a name looked for in PATH. On Windows the ending may be left out
        // (.com, .exe, .bat, .cmd), so "npx" finds npx.cmd.
        std::string program;
        // Each one reaches the program whole: none is split or joined.
        std::vector<std::string> arguments;
        // Variables set over the editor's own.
        std::vector<std::pair<std::string, std::string>> environment;
        // Where the program starts. Empty: where the editor is.
        std::filesystem::path directory;
    };

    AgentProcess() = default;
    ~AgentProcess();

    AgentProcess(const AgentProcess&) = delete;
    AgentProcess& operator=(const AgentProcess&) = delete;

    // False with the reason in error when the program is not found or cannot be started.
    bool start(const Launch& launch, std::string& error);
    bool started() const { return m_started; }

    // Waits for bytes. 0 at the end of the stream, which is also what a read gives once the
    // program is gone or kill was called.
    int readOutput(char* buffer, int size);
    int readError(char* buffer, int size);
    // Waits until all of it is written. False when the program no longer reads.
    bool write(const char* data, std::size_t size);
    // The end of the program's standard input: how it is asked to leave.
    void closeInput();

    // True once the program has ended, waiting up to that long for it.
    bool wait(int milliseconds);
    // True with the program's exit code once it has ended.
    bool exited(int& exitCode);
    // Ends the program and every program it started.
    void kill();
    // Lets go of the pipes and the program, ending it first if it still runs.
    void close();

    // The file a program name stands for, as start finds it. A name with a folder in it is
    // taken from directory (empty: where the editor is); a bare name is looked for in
    // pathList (empty: the editor's PATH). Empty when there is none.
    static std::filesystem::path findProgram(
        const std::string& program,
        const std::filesystem::path& directory = {},
        const std::string& pathList = {});

private:
    int readStream(bool error, char* buffer, int size);

    bool m_started = false;
    std::atomic<bool> m_killed{false};
    std::mutex m_inputMutex;
#ifdef _WIN32
    void* m_process = nullptr;
    void* m_job = nullptr;
    void* m_input = nullptr;
    void* m_output = nullptr;
    void* m_error = nullptr;
#else
    int m_pid = -1;
    int m_input = -1;
    int m_output = -1;
    int m_error = -1;
    // Written by kill: what a read or a write that waits also listens to.
    int m_wake[2] = {-1, -1};
    bool m_reaped = false;
    bool m_groupKilled = false;
    int m_exitCode = 0;
#endif
};
