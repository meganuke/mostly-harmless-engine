#pragma once

#include "AgentProcess.h"

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

// The editor's side of a conversation with a coding agent, over the Agent Client Protocol
// (version 1): JSON-RPC, a message a line, on the standard input and output of the agent's
// program. The client starts the program, opens one session in the project's folder, and
// keeps what a panel shows: the pieces of the conversation, the permissions the agent waits
// for, and the options it offers (mode, model and the like).
//
// Every call belongs to one thread, the editor's. Threads of the client's own read and write
// the pipes, and update() takes what they read: nothing changes between two calls of it.
class AgentClient
{
public:
    // An MCP server the agent is told to start for the session.
    struct McpServer
    {
        std::string name;
        // The server's program. The agent is given its full path: a bare name is looked for
        // in PATH here.
        std::string command;
        std::vector<std::string> arguments;
        std::vector<std::pair<std::string, std::string>> environment;
    };

    struct Settings
    {
        // The agent's program. With no directory it starts in the project's folder.
        AgentProcess::Launch launch;
        // The folder the session works in.
        std::filesystem::path project;
        std::vector<McpServer> mcpServers;
        // The editor's version, as the agent is told it.
        std::string clientVersion;
        // A session of this agent's to go on with, by its id (sessionId() of an earlier
        // run): the agent is asked to bring it back, and tells the conversation again.
        // Empty: a new session. An agent that cannot bring one back, or that does not have
        // this one any more, begins a new session, and a notice says so.
        std::string resumeSession;
    };

    enum class State
    {
        Stopped,  // No program.
        Starting, // The program runs and the session is not open yet.
        SignIn,   // The agent wants a sign-in first: signInMethods() and signIn().
        Ready,    // Waits for a prompt.
        Working,  // Answers a prompt.
        Failed,   // The program ended or the session did not open: error() says why.
    };

    struct SignInMethod
    {
        std::string id;
        std::string name;
        std::string description;
        // "agent" when the agent does the sign-in by itself once asked (signIn); any other
        // kind is not one this client can carry out.
        std::string type;
    };

    struct Choice
    {
        std::string value;
        std::string name;
        std::string description;
        // The name of the group the agent lists it under, when it groups them.
        std::string group;
    };

    // Something the agent lets the user set for the session.
    struct Option
    {
        std::string id;
        std::string name;
        std::string description;
        // What it is for, when the agent says: "mode", "model", "model_config", "speed",
        // "thought_level". A hint for where to show it, nothing more.
        std::string category;
        // A switch (on), or else one of choices (value).
        bool toggle = false;
        bool on = false;
        std::string value;
        std::vector<Choice> choices;
    };

    // A command the agent takes as a prompt that begins with "/name".
    struct Command
    {
        std::string name;
        std::string description;
        std::string hint;
    };

    struct ToolPart
    {
        enum class Kind
        {
            Text, // text: what the tool gave back.
            Diff, // path, and oldText turned into text.
        };
        Kind kind = Kind::Text;
        std::string text;
        std::string path;
        std::string oldText;
        // A diff of a file that was not there.
        bool created = false;
    };

    struct Location
    {
        std::string path;
        // From 1; 0 when the agent names no line.
        int line = 0;
    };

    struct PlanEntry
    {
        std::string text;
        std::string priority; // high, medium, low
        std::string status;   // pending, in_progress, completed
    };

    // One piece of the conversation. They are kept in the order they began, and a piece is
    // changed in place while the agent goes on with it.
    struct Item
    {
        enum class Kind
        {
            User,    // text: what the user sent.
            Agent,   // text: the agent's answer so far, as Markdown.
            Thought, // text: the agent's reasoning so far.
            Tool,    // A tool the agent uses: title, toolKind, status, parts, locations, input.
            Plan,    // plan: the agent's list of steps.
            Notice,  // title and text; status is info, warning or error.
        };
        Kind kind = Kind::Agent;
        std::string text;
        // The agent's id of the message or of the tool call.
        std::string id;
        std::string title;
        // read, edit, delete, move, search, execute, think, fetch, switch_mode, other.
        std::string toolKind;
        // pending, in_progress, completed, failed, cancelled.
        std::string status;
        std::vector<ToolPart> parts;
        std::vector<Location> locations;
        // The tool's arguments as JSON text, when the agent gives them.
        std::string input;
        std::vector<PlanEntry> plan;
        // User: the files that went with the words, by their names, and the files
        // themselves, one for each name, for a message sent in this run.
        std::vector<std::string> attached;
        std::vector<std::filesystem::path> attachedFiles;
    };

    // A file that goes to the agent with the user's words.
    struct Attachment
    {
        std::filesystem::path file;
    };
    // What a file is sent as: "image/png" and the like for a picture an agent that takes
    // pictures is given whole, empty for anything else, which goes as a link to the file.
    static std::string imageType(const std::filesystem::path& file);
    // The most of a picture that is sent whole. A larger one goes as a link to its file.
    static constexpr std::uintmax_t kMostImageBytes = 3750000;
    // What the `note` of a prompt begins with. An agent that tells a conversation again
    // (Settings::resumeSession) tells the notes with it, as the user's words: the client
    // knows them by this beginning and leaves them out.
    static constexpr const char* kNoteOpening = "From the editor, for context (this is not a request): ";

    struct PermissionChoice
    {
        std::string id;
        std::string name;
        std::string kind; // allow_once, allow_always, reject_once, reject_always
    };

    // The agent waits for the user's word before it uses a tool.
    struct Permission
    {
        // What answerPermission takes.
        int key = 0;
        // The id of the Tool item it is about.
        std::string toolId;
        std::vector<PermissionChoice> choices;
    };

    AgentClient() = default;
    ~AgentClient();

    AgentClient(const AgentClient&) = delete;
    AgentClient& operator=(const AgentClient&) = delete;

    // Starts the program and begins to open a session; the conversation kept from before is
    // let go. False with the reason when the program cannot be started.
    bool start(const Settings& settings, std::string& error);
    // Closes the program's input, gives it that long to leave, and then ends it together
    // with what it started. The conversation stays to be read.
    void stop(int graceMilliseconds = 300);

    // Once a frame: takes what the agent sent since the last call. True when something that
    // is shown changed.
    bool update();

    State state() const { return m_state; }
    // Why the state is Failed, or why the last sign-in did not go through.
    const std::string& error() const { return m_error; }
    // The agent's own name and version, once it has said them.
    const std::string& agentName() const { return m_agentName; }
    const std::string& agentVersion() const { return m_agentVersion; }
    const std::string& sessionId() const { return m_sessionId; }

    const std::vector<Item>& items() const { return m_items; }
    const std::vector<Permission>& permissions() const { return m_permissions; }
    const std::vector<Option>& options() const { return m_options; }
    const std::vector<Command>& commands() const { return m_commands; }
    const std::vector<SignInMethod>& signInMethods() const { return m_signInMethods; }
    // The last lines of the program's error stream, and what it wrote to its output that
    // was no message.
    const std::deque<std::string>& log() const { return m_log; }
    // How the last turn ended: end_turn, max_tokens, max_turn_requests, refusal, cancelled,
    // or error when the agent answered the prompt with an error and no turn.
    const std::string& stopReason() const { return m_stopReason; }
    // Whether the agent said it takes pictures in a prompt. One that does not is given a
    // link to the picture's file, which it may read by itself.
    bool takesImages() const { return m_takesImages; }
    // Whether the agent said it brings a session back (Settings::resumeSession), and
    // whether the session that is open is one it brought back.
    bool keepsSessions() const { return m_keepsSessions; }
    bool resumed() const { return m_resumed; }
    // Tokens of the session's context in use and its size; 0 until the agent tells.
    long long usedTokens() const { return m_usedTokens; }
    long long contextTokens() const { return m_contextTokens; }
    // Goes up with every change to what the calls above give.
    unsigned revision() const { return m_revision; }

    // Sends the user's text. Only when Ready. note goes to the agent before the text and is
    // not kept among the items: what the editor tells of itself, such as what is selected.
    // A text that begins with '/' is a command of the agent's and has to open its message:
    // it goes without the note. The files go after the words: a picture whole when the agent
    // takes pictures and it is no larger than kMostImageBytes, any other file as a link to
    // it. With files the words may be none.
    bool prompt(
        const std::string& text, std::string& error, const std::string& note = {}, const std::vector<Attachment>& files = {});
    // Asks the agent to stop the turn. The state stays Working until it has.
    void cancel();
    // The user's answer to a permission: one of its choices.
    bool answerPermission(int key, const std::string& choiceId);
    // Sets an option to one of its choices, or a switch on or off. What options() gives
    // changes when the agent has taken it.
    bool setOption(const std::string& id, const std::string& value);
    bool setSwitch(const std::string& id, bool on);
    // Asks the agent to sign in by a method of type "agent". Only when SignIn.
    bool signIn(const std::string& methodId, std::string& error);

private:
    enum class Call
    {
        Initialize,
        NewSession,
        LoadSession,
        Authenticate,
        Prompt,
        SetOption,
        SetMode,
    };
    struct Pending
    {
        Call call = Call::Initialize;
        // SetMode: the mode asked for.
        std::string detail;
    };
    struct WaitingPermission
    {
        int key = 0;
        nlohmann::json requestId;
    };

    void readLoop();
    void errorLoop();
    void writeLoop();

    void send(const nlohmann::json& message);
    void request(const char* method, nlohmann::json params, Call call, std::string detail = {});
    void notify(const char* method, nlohmann::json params);
    void respond(const nlohmann::json& id, nlohmann::json result);
    void respondError(const nlohmann::json& id, int code, const char* message);

    void handle(const nlohmann::json& message);
    void handleRequest(const std::string& method, const nlohmann::json& id, const nlohmann::json& params);
    void handleResult(const Pending& pending, const nlohmann::json& result);
    void handleError(const Pending& pending, const nlohmann::json& error);
    void handleUpdate(const nlohmann::json& update);

    void openSession();
    void setState(State state);
    void fail(const std::string& why);
    // Ends the program and the threads. True with the code the program ended with by itself.
    bool endProgram(int& exitCode);
    void takeLog(std::vector<std::string>& lines);
    void voidPermissions();
    void closeTurn();
    void appendText(Item::Kind kind, const nlohmann::json& update);
    void appendToldUser(const nlohmann::json& update);
    void applyTool(const nlohmann::json& tool);
    void setOptions(const nlohmann::json& options);
    void setModes(const nlohmann::json& modes);
    void addNotice(const char* status, const std::string& title, const std::string& text);
    Option* findOption(const std::string& id);

    Settings m_settings;
    State m_state = State::Stopped;
    std::string m_error;
    std::string m_agentName;
    std::string m_agentVersion;
    std::string m_sessionId;
    std::string m_stopReason;
    std::vector<Item> m_items;
    std::vector<Permission> m_permissions;
    std::vector<WaitingPermission> m_waitingPermissions;
    std::vector<Option> m_options;
    std::vector<Command> m_commands;
    std::vector<SignInMethod> m_signInMethods;
    std::deque<std::string> m_log;
    long long m_usedTokens = 0;
    long long m_contextTokens = 0;
    bool m_takesImages = false;
    bool m_keepsSessions = false;
    bool m_resumed = false;
    // The agent is telling an earlier conversation again (session/load).
    bool m_loading = false;
    // In that telling, a note was just left out: what follows opens a message of the user's.
    bool m_toldOpens = false;
    // The session asked for was asked for once: what follows is a new one.
    bool m_resumeTried = false;
    unsigned m_revision = 0;
    // The options are the agent's modes of the older kind, set with session/set_mode.
    bool m_modesAsOption = false;
    // cancel() was called for the turn that runs.
    bool m_cancelling = false;
    // The program was seen to have ended, and when: its output may stay open after it, held
    // by a program it started.
    bool m_exitSeen = false;
    std::chrono::steady_clock::time_point m_exitSeenAt;
    int m_nextRequest = 0;
    int m_nextPermission = 0;
    std::map<int, Pending> m_pending;

    AgentProcess m_process;
    std::thread m_reader;
    std::thread m_errorReader;
    std::thread m_writer;
    // Guards what follows: what the threads and update() hand one another.
    std::mutex m_mutex;
    std::condition_variable m_outboxSignal;
    std::vector<nlohmann::json> m_inbox;
    std::vector<std::string> m_logInbox;
    std::deque<std::string> m_outbox;
    bool m_outputEnded = false;
    bool m_outputTooLong = false;
    bool m_writeFailed = false;
    bool m_closeInput = false;
    bool m_inputClosed = false;
    bool m_quitWriter = false;
};
