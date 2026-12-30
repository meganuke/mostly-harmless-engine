// Tests of the editor's agent client (AgentProcess, AgentClient) and of the user's agents
// (AgentSettings). They open no window and need no agent installed: this same program,
// started with --agent, plays the agent on the other side of the pipes and answers by a script.
// EditorTests starts it the same way, to draw the agent panel against it.

#include "AgentClient.h"
#include "AgentProcess.h"
#include "AgentSettings.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <fcntl.h>
#include <io.h>
#else
#include <csignal>
#include <unistd.h>
#endif

namespace
{
using json = nlohmann::json;

// ---------------------------------------------------------------------------------------
// What both sides use.

#ifdef _WIN32
std::string narrow(const std::wstring& wide)
{
    if (wide.empty())
    {
        return {};
    }
    const int length =
        WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    std::string text(static_cast<std::size_t>(std::max(length, 0)), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), text.data(), length, nullptr, nullptr);
    return text;
}
#endif

std::string variable(const char* name)
{
#ifdef _WIN32
    const std::wstring wide(name, name + std::strlen(name));
    wchar_t value[1024]{};
    const DWORD length = GetEnvironmentVariableW(wide.c_str(), value, 1024);
    return (length > 0 && length < 1024) ? narrow(std::wstring(value, length)) : std::string();
#else
    const char* value = std::getenv(name);
    return value ? value : "";
#endif
}

std::filesystem::path selfPath(const std::string& firstArgument)
{
#ifdef _WIN32
    (void)firstArgument;
    wchar_t buffer[4096]{};
    const DWORD length = GetModuleFileNameW(nullptr, buffer, 4096);
    return std::filesystem::path(std::wstring(buffer, length));
#else
    std::error_code ec;
    const std::filesystem::path own = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (!ec && !own.empty())
    {
        return own;
    }
    return std::filesystem::absolute(firstArgument, ec);
#endif
}

void sleepFor(int milliseconds)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(milliseconds));
}

// Starts this program again with one argument, sharing the standard streams it was given,
// and gives the new program's process id.
long long startAgain(const std::filesystem::path& self, const char* argument)
{
#ifdef _WIN32
    std::wstring command = L"\"" + self.wstring() + L"\" " + std::wstring(argument, argument + std::strlen(argument));
    STARTUPINFOW startup{};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(
            self.wstring().c_str(), command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &startup,
            &process))
    {
        return 0;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    return static_cast<long long>(process.dwProcessId);
#else
    const pid_t child = fork();
    if (child == 0)
    {
        execl(self.c_str(), self.c_str(), argument, static_cast<char*>(nullptr));
        _exit(127);
    }
    return static_cast<long long>(child);
#endif
}

bool processRuns(long long id)
{
#ifdef _WIN32
    const HANDLE process = OpenProcess(SYNCHRONIZE, FALSE, static_cast<DWORD>(id));
    if (!process)
    {
        return false;
    }
    const bool runs = WaitForSingleObject(process, 0) == WAIT_TIMEOUT;
    CloseHandle(process);
    return runs;
#else
    return ::kill(static_cast<pid_t>(id), 0) == 0;
#endif
}

// ---------------------------------------------------------------------------------------
// The other side: an agent that answers by a script.

struct SimulatedAgent
{
    enum class Waiting
    {
        Nothing,
        Permission,
        Cancel,
        ClientAnswer,
    };

    std::string scenario;
    std::filesystem::path self;
    std::vector<std::string> arguments;
    json clientCapabilities = json::object();
    json clientInfo = json::object();
    bool authenticated = false;
    int signInTries = 0;
    std::string sessionCwd;
    // The session that is open: the one it opened, or the one it was asked to go on with.
    std::string session = "sess_1";
    json servers = json::array();
    std::string mode = "ask";
    std::string model = "fast";
    bool web = false;
    // The turn that runs.
    json promptId;
    Waiting waiting = Waiting::Nothing;
    json waitingId;
    std::string toolId;
    bool cancelSeen = false;
    bool sawPermissionAnswer = false;
    json lateId;
    std::string lateOutcome = "none";
    int nextId = 1000;
    int nextTool = 0;

    void send(const json& message) const
    {
        std::string line = message.dump();
        line += scenario == "crlf" ? "\r\n" : "\n";
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fflush(stdout);
    }

    void respond(const json& id, const json& result) const
    {
        json message = json::object();
        message["jsonrpc"] = "2.0";
        message["id"] = id;
        message["result"] = result;
        send(message);
    }

    void refuse(const json& id, int code, const char* why, const json& data = json()) const
    {
        json message = json::object();
        message["jsonrpc"] = "2.0";
        message["id"] = id;
        message["error"]["code"] = code;
        message["error"]["message"] = why;
        if (!data.is_null())
        {
            message["error"]["data"] = data;
        }
        send(message);
    }

    void update(json content, const char* named = nullptr) const
    {
        json message = json::object();
        message["jsonrpc"] = "2.0";
        message["method"] = "session/update";
        message["params"]["sessionId"] = named ? std::string(named) : session;
        message["params"]["update"] = std::move(content);
        send(message);
    }

    void chunk(const char* kind, const std::string& words, const char* messageId = nullptr) const
    {
        json content = json::object();
        content["sessionUpdate"] = kind;
        if (messageId)
        {
            content["messageId"] = messageId;
        }
        content["content"]["type"] = "text";
        content["content"]["text"] = words;
        update(std::move(content));
    }

    void endTurn(const char* reason = "end_turn")
    {
        json result = json::object();
        result["stopReason"] = reason;
        respond(promptId, result);
        promptId = json();
        waiting = Waiting::Nothing;
        cancelSeen = false;
    }

    static json choice(const char* value, const char* name, const char* description = nullptr)
    {
        json entry = json::object();
        entry["value"] = value;
        entry["name"] = name;
        if (description)
        {
            entry["description"] = description;
        }
        return entry;
    }

    json options() const
    {
        json list = json::array();

        json modeOption = json::object();
        modeOption["id"] = "mode";
        modeOption["name"] = "Mode";
        modeOption["category"] = "mode";
        modeOption["type"] = "select";
        modeOption["currentValue"] = mode;
        modeOption["options"] = json::array();
        modeOption["options"].push_back(choice("ask", "Ask", "Asks before it changes a file"));
        modeOption["options"].push_back(choice("code", "Code"));
        list.push_back(modeOption);

        json quick = json::object();
        quick["group"] = "quick";
        quick["name"] = "Quick";
        quick["options"] = json::array();
        quick["options"].push_back(choice("fast", "Fast"));
        json careful = json::object();
        careful["group"] = "careful";
        careful["name"] = "Careful";
        careful["options"] = json::array();
        careful["options"].push_back(choice("slow", "Slow"));
        json modelOption = json::object();
        modelOption["id"] = "model";
        modelOption["name"] = "Model";
        modelOption["category"] = "model";
        modelOption["type"] = "select";
        modelOption["currentValue"] = model;
        modelOption["options"] = json::array();
        modelOption["options"].push_back(quick);
        modelOption["options"].push_back(careful);
        list.push_back(modelOption);

        // An option that depends on another: only the fast model has it.
        if (model == "fast")
        {
            json thought = json::object();
            thought["id"] = "thought";
            thought["name"] = "Effort";
            thought["category"] = "thought_level";
            thought["type"] = "select";
            thought["currentValue"] = "low";
            thought["options"] = json::array();
            thought["options"].push_back(choice("low", "Low"));
            thought["options"].push_back(choice("high", "High"));
            list.push_back(thought);
        }

        // A kind of option no client knows.
        json dial = json::object();
        dial["id"] = "dial";
        dial["name"] = "Dial";
        dial["type"] = "slider";
        dial["currentValue"] = 3;
        list.push_back(dial);

        const bool switches = clientCapabilities.contains("session") &&
                              clientCapabilities["session"].contains("configOptions") &&
                              clientCapabilities["session"]["configOptions"].contains("boolean");
        if (switches)
        {
            json webOption = json::object();
            webOption["id"] = "web";
            webOption["name"] = "Web search";
            webOption["type"] = "boolean";
            webOption["currentValue"] = web;
            list.push_back(webOption);
        }
        return list;
    }

    void askPermission()
    {
        toolId = "call_" + std::to_string(++nextTool);
        json tool = json::object();
        tool["sessionUpdate"] = "tool_call";
        tool["toolCallId"] = toolId;
        tool["title"] = "Write notes.txt";
        tool["kind"] = "edit";
        tool["status"] = "pending";
        tool["locations"] = json::array();
        json location = json::object();
        location["path"] = "/project/notes.txt";
        location["line"] = 3;
        tool["locations"].push_back(location);
        tool["rawInput"]["path"] = "notes.txt";
        update(tool);

        json diff = json::object();
        diff["type"] = "diff";
        diff["path"] = "/project/notes.txt";
        diff["oldText"] = "old";
        diff["newText"] = "new";
        const auto option = [](const char* id, const char* name, const char* kind) {
            json entry = json::object();
            entry["optionId"] = id;
            entry["name"] = name;
            entry["kind"] = kind;
            return entry;
        };
        waitingId = ++nextId;
        json message = json::object();
        message["jsonrpc"] = "2.0";
        message["id"] = waitingId;
        message["method"] = "session/request_permission";
        message["params"]["sessionId"] = session;
        message["params"]["toolCall"]["toolCallId"] = toolId;
        message["params"]["toolCall"]["content"] = json::array();
        message["params"]["toolCall"]["content"].push_back(diff);
        message["params"]["options"] = json::array();
        message["params"]["options"].push_back(option("allow", "Allow", "allow_once"));
        message["params"]["options"].push_back(option("always", "Always allow", "allow_always"));
        message["params"]["options"].push_back(option("reject", "Reject", "reject_once"));
        send(message);
    }

    void plan(const char* firstStatus) const
    {
        const auto step = [](const char* words, const char* priority, const char* status) {
            json entry = json::object();
            entry["content"] = words;
            entry["priority"] = priority;
            entry["status"] = status;
            return entry;
        };
        json content = json::object();
        content["sessionUpdate"] = "plan";
        content["entries"] = json::array();
        content["entries"].push_back(step("Write the file", "high", firstStatus));
        content["entries"].push_back(step("Tell the user", "low", "pending"));
        update(content);
    }

    void toolStatus(const char* status, const char* output = nullptr) const
    {
        json content = json::object();
        content["sessionUpdate"] = "tool_call_update";
        content["toolCallId"] = toolId;
        content["status"] = status;
        if (output)
        {
            json part = json::object();
            part["type"] = "content";
            part["content"]["type"] = "text";
            part["content"]["text"] = output;
            content["content"] = json::array();
            content["content"].push_back(part);
        }
        update(content);
    }

    void onPrompt(const json& id, const json& params)
    {
        promptId = id;
        // The user's words are the last piece: what the editor tells of itself comes first.
        std::string words;
        std::string told;
        int pieces = 0;
        // What came with the words that is no text: a picture given whole, a link to a file.
        std::string files;
        if (params.contains("prompt") && params["prompt"].is_array() && !params["prompt"].empty())
        {
            pieces = static_cast<int>(params["prompt"].size());
            int texts = 0;
            for (const json& block : params["prompt"])
            {
                const std::string type = block.value("type", std::string());
                if (type == "text")
                {
                    if (texts++ == 0 && pieces > 1)
                    {
                        told = block.value("text", std::string());
                    }
                    words = block.value("text", std::string());
                }
                else if (type == "image")
                {
                    files += "[image " + block.value("mimeType", std::string()) + " " +
                             std::to_string(block.value("data", std::string()).size()) + " letters " + block.value("uri", std::string()) + "]";
                }
                else if (type == "resource_link")
                {
                    files += "[link " + block.value("name", std::string()) + " " + block.value("mimeType", std::string("-")) + " " +
                             block.value("uri", std::string()) + "]";
                }
            }
            // One piece of text is the user's words, with nothing told before them.
            if (texts < 2)
            {
                told.clear();
            }
        }

        if (words == "hello")
        {
            chunk("agent_thought_chunk", "thinking");
            chunk("agent_message_chunk", "Hel", "m1");
            chunk("agent_message_chunk", "lo", "m1");
            chunk("agent_message_chunk", "Second", "m2");
            // The user's words, which a client that sent them does not show twice.
            chunk("user_message_chunk", "hello", "u1");
            endTurn();
        }
        else if (words == "edit")
        {
            plan("pending");
            askPermission();
            waiting = Waiting::Permission;
        }
        else if (words == "wait")
        {
            toolId = "call_" + std::to_string(++nextTool);
            json tool = json::object();
            tool["sessionUpdate"] = "tool_call";
            tool["toolCallId"] = toolId;
            tool["title"] = "Sleeping";
            tool["kind"] = "execute";
            tool["status"] = "in_progress";
            update(tool);
            waiting = Waiting::Cancel;
        }
        else if (words == "env")
        {
            json seen = json::object();
            std::error_code ec;
            seen["cwd"] = std::filesystem::current_path(ec).u8string();
            seen["sessionCwd"] = sessionCwd;
            seen["mcpServers"] = servers;
            seen["variable"] = variable("MH_AGENT_TEST");
            seen["arguments"] = arguments;
            seen["clientInfo"] = clientInfo;
            seen["clientCapabilities"] = clientCapabilities;
            chunk("agent_message_chunk", seen.dump());
            endTurn();
        }
        else if (words == "noise")
        {
            std::fputs("this is not json\n", stdout);
            std::fputs("[1, 2, 3]\n", stdout);
            std::fflush(stdout);
            std::fputs("warning: noisy\n", stderr);
            std::fflush(stderr);
            json unknown = json::object();
            unknown["sessionUpdate"] = "something_new";
            unknown["content"]["type"] = "text";
            unknown["content"]["text"] = "from the future";
            update(unknown);
            json foreign = json::object();
            foreign["sessionUpdate"] = "agent_message_chunk";
            foreign["content"]["type"] = "text";
            foreign["content"]["text"] = "from another session";
            update(foreign, "sess_other");
            json custom = json::object();
            custom["jsonrpc"] = "2.0";
            custom["method"] = "_example/opened";
            custom["params"]["path"] = "x";
            send(custom);
            // An answer to nothing the client asked.
            respond(424242, json::object());
            // Something the client does not offer.
            waitingId = ++nextId;
            json ask = json::object();
            ask["jsonrpc"] = "2.0";
            ask["id"] = waitingId;
            ask["method"] = "fs/read_text_file";
            ask["params"]["sessionId"] = session;
            ask["params"]["path"] = "/project/notes.txt";
            send(ask);
            waiting = Waiting::ClientAnswer;
        }
        else if (words == "big")
        {
            chunk("agent_message_chunk", std::string(3000000, 'x') + "END");
            endTurn();
        }
        else if (words == "error")
        {
            json data = json::object();
            data["details"] = "boom";
            refuse(promptId, -32603, "Internal error", data);
            promptId = json();
        }
        else if (words == "die")
        {
            std::fputs("fatal: boom\n", stderr);
            std::fflush(stderr);
            std::exit(3);
        }
        else if (words == "mode")
        {
            if (scenario == "modes")
            {
                mode = "ask";
                json content = json::object();
                content["sessionUpdate"] = "current_mode_update";
                content["currentModeId"] = mode;
                update(content);
            }
            else
            {
                mode = "code";
                json content = json::object();
                content["sessionUpdate"] = "config_option_update";
                content["configOptions"] = options();
                update(content);
            }
            endTurn();
        }
        else if (words == "askend")
        {
            askPermission();
            endTurn();
        }
        else if (words == "late")
        {
            endTurn();
            askPermission();
            lateId = waitingId;
        }
        else if (words == "report")
        {
            chunk("agent_message_chunk", "late=" + lateOutcome + " answered=" + (sawPermissionAnswer ? "1" : "0"));
            endTurn();
        }
        else if (words == "spawn")
        {
            chunk("agent_message_chunk", std::to_string(startAgain(self, "--sleep")));
            endTurn();
        }
        else if (words == "limit")
        {
            endTurn("max_tokens");
        }
        else if (words == "files" || (words.empty() && !files.empty()))
        {
            chunk("agent_message_chunk", std::to_string(pieces) + " pieces " + files);
            endTurn();
        }
        else if (words == "pieces" || words == "/pieces" || words == "  /pieces now")
        {
            chunk("agent_message_chunk", std::to_string(pieces) + " pieces, told: " + told);
            endTurn();
        }
        else
        {
            chunk("agent_message_chunk", "echo: " + words);
            endTurn();
        }
    }

    void onAnswer(const json& message)
    {
        const json& id = message["id"];
        if (!lateId.is_null() && id == lateId)
        {
            lateId = json();
            if (message.contains("result") && message["result"].contains("outcome"))
            {
                lateOutcome = message["result"]["outcome"].value("outcome", std::string("?"));
            }
            return;
        }
        if (waiting == Waiting::ClientAnswer && id == waitingId)
        {
            int code = 0;
            if (message.contains("error"))
            {
                code = message["error"].value("code", 0);
            }
            chunk("agent_message_chunk", "fs=" + std::to_string(code));
            json notice = json::object();
            notice["sessionUpdate"] = "notice";
            notice["severity"] = "warning";
            notice["title"] = "MCP server unavailable";
            notice["description"] = "Continuing without it.";
            update(notice);
            json usage = json::object();
            usage["sessionUpdate"] = "usage_update";
            usage["used"] = 53000;
            usage["size"] = 200000;
            usage["cost"]["amount"] = 0.045;
            usage["cost"]["currency"] = "USD";
            update(usage);
            endTurn();
            return;
        }
        if (id == waitingId && promptId.is_null())
        {
            // An answer to a question of a turn that is over.
            sawPermissionAnswer = true;
            return;
        }
        if (waiting != Waiting::Permission || id != waitingId)
        {
            return;
        }
        std::string outcome;
        std::string option;
        if (message.contains("result") && message["result"].contains("outcome"))
        {
            outcome = message["result"]["outcome"].value("outcome", std::string());
            option = message["result"]["outcome"].value("optionId", std::string());
        }
        if (outcome == "cancelled")
        {
            chunk("agent_message_chunk", std::string("outcome=cancelled cancel=") + (cancelSeen ? "1" : "0"));
            endTurn("cancelled");
        }
        else if (option == "allow" || option == "always")
        {
            toolStatus("in_progress");
            plan("completed");
            toolStatus("completed", "wrote 3 bytes");
            chunk("agent_message_chunk", "done");
            endTurn();
        }
        else
        {
            toolStatus("failed");
            chunk("agent_message_chunk", "refused");
            endTurn();
        }
    }

    void onMessage(const json& message)
    {
        if (!message.is_object())
        {
            return;
        }
        const std::string method = message.value("method", std::string());
        const json params = message.value("params", json::object());
        if (method.empty())
        {
            if (message.contains("id"))
            {
                onAnswer(message);
            }
            return;
        }
        if (!message.contains("id"))
        {
            if (method != "session/cancel")
            {
                return;
            }
            if (waiting == Waiting::Cancel)
            {
                // Told after the cancel: a client still takes it.
                toolStatus("failed");
                endTurn("cancelled");
            }
            else if (waiting == Waiting::Permission)
            {
                cancelSeen = true;
            }
            return;
        }
        const json& id = message["id"];
        if (method == "initialize")
        {
            clientCapabilities = params.value("clientCapabilities", json::object());
            clientInfo = params.value("clientInfo", json::object());
            json result = json::object();
            result["protocolVersion"] = scenario == "v2" ? 2 : 1;
            result["agentCapabilities"]["loadSession"] = false;
            if (scenario == "images")
            {
                result["agentCapabilities"]["promptCapabilities"]["image"] = true;
            }
            if (scenario == "keeps" || scenario == "keeps-auth")
            {
                result["agentCapabilities"]["loadSession"] = true;
            }
            result["agentInfo"]["name"] = "sim";
            result["agentInfo"]["title"] = "Simulated Agent";
            result["agentInfo"]["version"] = "0.1";
            result["authMethods"] = json::array();
            if (scenario == "auth" || scenario == "keeps-auth")
            {
                json own = json::object();
                own["id"] = "agent-login";
                own["name"] = "Agent login";
                own["description"] = "Sign in using the agent's login flow";
                result["authMethods"].push_back(own);
                json terminal = json::object();
                terminal["id"] = "terminal-login";
                terminal["name"] = "Log in from the terminal";
                terminal["type"] = "terminal";
                terminal["args"] = json::array({"--login"});
                result["authMethods"].push_back(terminal);
            }
            respond(id, result);
        }
        else if (method == "authenticate")
        {
            ++signInTries;
            if (params.value("methodId", std::string()) != "agent-login" || signInTries == 1)
            {
                refuse(id, -32603, "try again");
                return;
            }
            authenticated = true;
            respond(id, json::object());
        }
        else if (method == "session/load" && (scenario == "keeps" || scenario == "keeps-auth"))
        {
            if (scenario == "keeps-auth" && !authenticated)
            {
                refuse(id, -32000, "Authentication required");
                return;
            }
            const std::string wanted = params.value("sessionId", std::string());
            if (wanted == "sess_half")
            {
                // Some of it told, and then the session is not there after all.
                session = wanted;
                chunk("user_message_chunk", "half a question", "u1");
                session = "sess_1";
                refuse(id, -32002, "Resource not found");
                return;
            }
            const char* told = "From the editor, for context (this is not a request): the open scene is a.json; no node is selected.";
            if (wanted == "sess_plain")
            {
                // An agent that names no message: what the editor told with each, the words,
                // a file that went with them, and two messages of the user's one after the other.
                session = wanted;
                chunk("user_message_chunk", told);
                chunk("user_message_chunk", "first words");
                json link = json::object();
                link["sessionUpdate"] = "user_message_chunk";
                link["content"]["type"] = "resource_link";
                link["content"]["uri"] = "file:///project/notes.txt";
                link["content"]["name"] = "notes.txt";
                update(std::move(link));
                chunk("user_message_chunk", std::string(told) + "\nsecond words");
                chunk("agent_message_chunk", "plain answer");
                respond(id, json::object());
                return;
            }
            // The one it keeps, and the one it gives every new session.
            if (wanted != "sess_kept" && wanted != "sess_1")
            {
                refuse(id, -32002, "Resource not found");
                return;
            }
            sessionCwd = params.value("cwd", std::string());
            servers = params.value("mcpServers", json::array());
            session = wanted;
            // The conversation of before, told again, and then the answer. What the editor
            // told with the first message comes back as the user's words.
            chunk("user_message_chunk", told, "u1");
            chunk("user_message_chunk", "an earlier ", "u1");
            chunk("user_message_chunk", "question", "u1");
            chunk("agent_thought_chunk", "thought then");
            chunk("agent_message_chunk", "an earlier answer", "m1");
            chunk("user_message_chunk", "and another", "u2");
            chunk("agent_message_chunk", "the last answer", "m2");
            json result = json::object();
            result["configOptions"] = options();
            respond(id, result);
        }
        else if (method == "session/new")
        {
            if ((scenario == "auth" || scenario == "auth-none" || scenario == "keeps-auth") && !authenticated)
            {
                refuse(id, -32000, "Authentication required");
                return;
            }
            sessionCwd = params.value("cwd", std::string());
            servers = params.value("mcpServers", json::array());
            // Told before the session's id: a client takes it all the same.
            json commands = json::object();
            commands["sessionUpdate"] = "available_commands_update";
            commands["availableCommands"] = json::array();
            json command = json::object();
            command["name"] = "web";
            command["description"] = "Search the web";
            command["input"]["hint"] = "what to look for";
            commands["availableCommands"].push_back(command);
            update(commands);
            json result = json::object();
            result["sessionId"] = "sess_1";
            if (scenario == "modes")
            {
                result["modes"]["currentModeId"] = mode;
                result["modes"]["availableModes"] = json::array();
                json ask = json::object();
                ask["id"] = "ask";
                ask["name"] = "Ask";
                ask["description"] = "Asks before it changes a file";
                json code = json::object();
                code["id"] = "code";
                code["name"] = "Code";
                result["modes"]["availableModes"].push_back(ask);
                result["modes"]["availableModes"].push_back(code);
            }
            else
            {
                result["configOptions"] = options();
            }
            respond(id, result);
        }
        else if (method == "session/set_config_option")
        {
            const std::string option = params.value("configId", std::string());
            if (option == "mode")
            {
                mode = params.value("value", mode);
            }
            else if (option == "model")
            {
                model = params.value("value", model);
            }
            else if (option == "web" && params.value("type", std::string()) == "boolean")
            {
                web = params.value("value", false);
            }
            else
            {
                refuse(id, -32602, "Invalid params");
                return;
            }
            json result = json::object();
            result["configOptions"] = options();
            respond(id, result);
        }
        else if (method == "session/set_mode")
        {
            mode = params.value("modeId", mode);
            respond(id, json::object());
        }
        else if (method == "session/prompt")
        {
            onPrompt(id, params);
        }
        else
        {
            refuse(id, -32601, "Method not found");
        }
    }
};

int runAgent(const std::vector<std::string>& arguments)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    SimulatedAgent agent;
    agent.scenario = arguments.size() > 2 ? arguments[2] : "basic";
    agent.self = selfPath(arguments[0]);
    agent.arguments.assign(arguments.begin() + 1, arguments.end());
    if (agent.scenario == "silent")
    {
        // Neither answers nor leaves when its input ends.
        sleepFor(60000);
        return 0;
    }
    std::string line;
    while (std::getline(std::cin, line))
    {
        const json message = json::parse(line, nullptr, false);
        if (!message.is_discarded())
        {
            agent.onMessage(message);
        }
    }
    // Asked to leave by the end of its input: it says that it did.
    std::ofstream("left.txt") << "left";
    return 0;
}

int runEcho()
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
    _setmode(_fileno(stderr), _O_BINARY);
#endif
    std::fputs("ready\n", stderr);
    std::fflush(stderr);
    std::string line;
    while (std::getline(std::cin, line))
    {
        line.push_back('\n');
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fflush(stdout);
    }
    return 7;
}

int runArguments(const std::vector<std::string>& arguments)
{
#ifdef _WIN32
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    json seen = json::object();
    seen["arguments"] = std::vector<std::string>(arguments.begin() + 2, arguments.end());
    std::error_code ec;
    seen["cwd"] = std::filesystem::current_path(ec).u8string();
    seen["variable"] = variable("MH_AGENT_TEST");
    const std::string line = seen.dump() + "\n";
    std::fwrite(line.data(), 1, line.size(), stdout);
    std::fflush(stdout);
    return 0;
}

// ---------------------------------------------------------------------------------------
// The tests.

int g_failed = 0;
int g_checked = 0;

#define CHECK(condition)                                                                    \
    do                                                                                      \
    {                                                                                       \
        ++g_checked;                                                                        \
        if (!(condition))                                                                   \
        {                                                                                   \
            ++g_failed;                                                                     \
            std::printf("FAILED line %d: %s\n", __LINE__, #condition);                      \
        }                                                                                   \
    } while (false)

std::filesystem::path g_self;
std::filesystem::path g_project;

using Clock = std::chrono::steady_clock;

int since(Clock::time_point from)
{
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - from).count());
}

// Calls update until the condition holds. False when it did not in time.
template <typename Until>
bool pump(AgentClient& client, const Until& until, int milliseconds = 15000)
{
    const Clock::time_point from = Clock::now();
    for (;;)
    {
        client.update();
        if (until())
        {
            return true;
        }
        if (since(from) >= milliseconds)
        {
            return false;
        }
        sleepFor(1);
    }
}

AgentClient::Settings settingsFor(const char* scenario)
{
    AgentClient::Settings settings;
    settings.launch.program = g_self.u8string();
    settings.launch.arguments = {"--agent", scenario};
    settings.project = g_project;
    settings.clientVersion = "1.2.3";
    return settings;
}

bool startReady(AgentClient& client, const char* scenario)
{
    std::string error;
    if (!client.start(settingsFor(scenario), error))
    {
        std::printf("start failed: %s\n", error.c_str());
        return false;
    }
    return pump(client, [&]() { return client.state() == AgentClient::State::Ready; });
}

bool turn(AgentClient& client, const char* words)
{
    std::string error;
    if (!client.prompt(words, error))
    {
        std::printf("prompt failed: %s\n", error.c_str());
        return false;
    }
    return pump(client, [&]() { return client.state() != AgentClient::State::Working; });
}

const AgentClient::Item* lastOf(const AgentClient& client, AgentClient::Item::Kind kind)
{
    for (auto item = client.items().rbegin(); item != client.items().rend(); ++item)
    {
        if (item->kind == kind)
        {
            return &*item;
        }
    }
    return nullptr;
}

const AgentClient::Option* optionOf(const AgentClient& client, const char* id)
{
    for (const AgentClient::Option& option : client.options())
    {
        if (option.id == id)
        {
            return &option;
        }
    }
    return nullptr;
}

bool logHas(const AgentClient& client, const char* words)
{
    for (const std::string& line : client.log())
    {
        if (line.find(words) != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

// Everything a stream gives until it ends.
std::string readAll(AgentProcess& process, bool error)
{
    std::string all;
    char buffer[4096];
    for (;;)
    {
        const int got = error ? process.readError(buffer, sizeof(buffer)) : process.readOutput(buffer, sizeof(buffer));
        if (got <= 0)
        {
            return all;
        }
        all.append(buffer, static_cast<std::size_t>(got));
    }
}

void testProcess()
{
    std::string error;
    {
        AgentProcess process;
        AgentProcess::Launch launch;
        launch.program = "mh-no-such-program-for-the-tests";
        CHECK(!process.start(launch, error));
        CHECK(error.find("mh-no-such-program-for-the-tests") != std::string::npos);
        CHECK(!process.started());
    }
    {
        // A folder that is not there.
        AgentProcess process;
        AgentProcess::Launch launch;
        launch.program = g_self.u8string();
        launch.arguments = {"--echo"};
        launch.directory = g_project / "no such folder";
        CHECK(!process.start(launch, error));
        CHECK(!error.empty());
    }
    {
        // What is written comes back, the error stream is its own, and the end of the input
        // is how the program is asked to leave.
        AgentProcess process;
        AgentProcess::Launch launch;
        launch.program = g_self.u8string();
        launch.arguments = {"--echo"};
        CHECK(process.start(launch, error));
        CHECK(process.started());
        const std::string sent = "hello\nsecond line\n";
        CHECK(process.write(sent.data(), sent.size()));
        std::string got;
        char buffer[256];
        while (got.size() < sent.size())
        {
            const int read = process.readOutput(buffer, sizeof(buffer));
            if (read <= 0)
            {
                break;
            }
            got.append(buffer, static_cast<std::size_t>(read));
        }
        CHECK(got == sent);
        int code = -1;
        CHECK(!process.exited(code));
        CHECK(!process.wait(50));
        process.closeInput();
        CHECK(process.wait(10000));
        CHECK(process.exited(code) && code == 7);
        CHECK(readAll(process, true) == "ready\n");
        CHECK(readAll(process, false).empty());
        CHECK(!process.write("x", 1));
        process.close();
        CHECK(!process.started());
    }
    {
        // Arguments reach the program as they are, with its folder and its variables.
        AgentProcess process;
        AgentProcess::Launch launch;
        launch.program = g_self.u8string();
        const std::vector<std::string> given = {
            "plain", "two words", "quote\"inside", "back\\slash\\", "ends in a space ", "",
            "a&b|c<d>e^f", "%PATH%", "(paren)", "\\\\server\\share\\", "\"", "tab\there",
            u8"\u00fcn\u00ef\u00a9ode \u65e5\u672c",
        };
        launch.arguments = {"--arguments"};
        launch.arguments.insert(launch.arguments.end(), given.begin(), given.end());
        launch.environment = {{"MH_AGENT_TEST", u8"v\u00e4rde 1"}};
        launch.directory = g_project;
        CHECK(process.start(launch, error));
        const json seen = json::parse(readAll(process, false), nullptr, false);
        CHECK(seen.is_object());
        if (seen.is_object())
        {
            CHECK(seen["arguments"].get<std::vector<std::string>>() == given);
            CHECK(seen["variable"] == u8"v\u00e4rde 1");
            std::error_code ec;
            CHECK(std::filesystem::equivalent(std::filesystem::u8path(seen["cwd"].get<std::string>()), g_project, ec));
        }
        CHECK(process.wait(10000));
        int code = -1;
        CHECK(process.exited(code) && code == 0);
    }
    {
        // A program that does not leave is ended, and the reads that wait end with it.
        AgentProcess process;
        AgentProcess::Launch launch;
        launch.program = g_self.u8string();
        launch.arguments = {"--sleep"};
        CHECK(process.start(launch, error));
        CHECK(!process.wait(100));
        std::string output = "not read";
        std::thread reader([&]() { output = readAll(process, false); });
        sleepFor(50);
        const Clock::time_point from = Clock::now();
        process.kill();
        reader.join();
        CHECK(since(from) < 5000);
        CHECK(output.empty());
        CHECK(process.wait(5000));
        process.close();
    }
    {
        // A name alone is looked for in PATH; a path is taken as it is.
        const std::string folder = g_self.parent_path().u8string();
        const std::string name = g_self.stem().u8string();
        std::error_code ec;
        CHECK(std::filesystem::equivalent(AgentProcess::findProgram(g_self.u8string()), g_self, ec));
        CHECK(std::filesystem::equivalent(AgentProcess::findProgram(g_self.filename().u8string(), {}, folder), g_self, ec));
        CHECK(AgentProcess::findProgram(g_self.filename().u8string(), {}, g_project.u8string()).empty());
        CHECK(AgentProcess::findProgram("mh-no-such-program-for-the-tests").empty());
        CHECK(AgentProcess::findProgram("").empty());
        // A folder is no program.
        CHECK(AgentProcess::findProgram(g_project.u8string()).empty());
#ifdef _WIN32
        // The ending may be left out.
        CHECK(std::filesystem::equivalent(AgentProcess::findProgram(name, {}, folder), g_self, ec));
        const std::string many = g_project.u8string() + ";;\"" + folder + "\"";
        CHECK(std::filesystem::equivalent(AgentProcess::findProgram(name, {}, many), g_self, ec));
#else
        (void)name;
#endif
    }
#ifdef _WIN32
    {
        // A batch file, as the launchers npm installs are: found by its name alone, and the
        // arguments go through cmd.exe whole.
        const std::filesystem::path tools = g_project / "tools with a space";
        std::filesystem::create_directories(tools);
        {
            std::ofstream batch(tools / "wrapped.cmd", std::ios::binary);
            batch << "@echo off\r\n\"" << g_self.u8string() << "\" --arguments %*\r\n";
        }
        AgentProcess process;
        AgentProcess::Launch launch;
        launch.program = "wrapped";
        launch.environment = {{"PATH", tools.u8string()}, {"MH_AGENT_TEST", "through"}};
        const std::vector<std::string> given = {
            "plain", "two words", "a&b|c<d>e^f", "(paren)", "ex!clam", "back\\slash\\", "@scope/pkg@1.2.3", "",
            u8"\u00fcn\u00ef\u00a9ode \u65e5\u672c",
        };
        launch.arguments = given;
        CHECK(process.start(launch, error));
        const json seen = json::parse(readAll(process, false), nullptr, false);
        CHECK(seen.is_object());
        if (seen.is_object())
        {
            CHECK(seen["arguments"].get<std::vector<std::string>>() == given);
            CHECK(seen["variable"] == "through");
        }
        CHECK(process.wait(10000));
        process.close();

        // What cmd.exe would read its own way is refused before anything runs.
        for (const char* unsafe : {"100%", "say \"hi\"", "two\nlines"})
        {
            launch.arguments = {unsafe};
            CHECK(!process.start(launch, error));
            CHECK(error.find("batch") != std::string::npos);
            CHECK(!process.started());
        }
    }
#endif
}

void testHandshakeAndTurns()
{
    AgentClient client;
    CHECK(client.state() == AgentClient::State::Stopped);
    CHECK(!client.update());
    std::string error;
    CHECK(!client.prompt("hello", error) && !error.empty());

    CHECK(client.start(settingsFor("basic"), error));
    CHECK(client.state() == AgentClient::State::Starting);
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.agentName() == "Simulated Agent");
    CHECK(client.agentVersion() == "0.1");
    CHECK(client.sessionId() == "sess_1");
    CHECK(client.signInMethods().empty());
    CHECK(client.items().empty());

    // The options: a choice, a choice in groups, one that depends on another, a switch, and
    // not the kind no client knows.
    CHECK(client.options().size() == 4);
    const AgentClient::Option* mode = optionOf(client, "mode");
    CHECK(mode && !mode->toggle && mode->value == "ask" && mode->category == "mode" && mode->choices.size() == 2);
    CHECK(mode && mode->choices.size() == 2 && mode->choices[0].description == "Asks before it changes a file");
    const AgentClient::Option* model = optionOf(client, "model");
    CHECK(model && model->value == "fast" && model->choices.size() == 2);
    CHECK(model && model->choices.size() == 2 && model->choices[0].group == "Quick" && model->choices[1].group == "Careful");
    CHECK(model && model->choices.size() == 2 && model->choices[1].value == "slow" && model->choices[1].name == "Slow");
    CHECK(optionOf(client, "thought") != nullptr);
    CHECK(optionOf(client, "dial") == nullptr);
    const AgentClient::Option* web = optionOf(client, "web");
    CHECK(web && web->toggle && !web->on);
    // Commands told before the session's id came.
    CHECK(client.commands().size() == 1);
    CHECK(client.commands().size() == 1 && client.commands()[0].name == "web" && client.commands()[0].hint == "what to look for");

    // A turn: the pieces of one message are one item, another message is another.
    const unsigned before = client.revision();
    CHECK(client.prompt("hello", error));
    CHECK(client.state() == AgentClient::State::Working);
    CHECK(!client.prompt("again", error) && error.find("still") != std::string::npos);
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.revision() != before);
    CHECK(client.stopReason() == "end_turn");
    CHECK(client.items().size() == 4);
    if (client.items().size() == 4)
    {
        CHECK(client.items()[0].kind == AgentClient::Item::Kind::User && client.items()[0].text == "hello");
        CHECK(client.items()[1].kind == AgentClient::Item::Kind::Thought && client.items()[1].text == "thinking");
        CHECK(client.items()[2].kind == AgentClient::Item::Kind::Agent && client.items()[2].text == "Hello");
        CHECK(client.items()[2].id == "m1");
        CHECK(client.items()[3].kind == AgentClient::Item::Kind::Agent && client.items()[3].text == "Second");
    }
    CHECK(!client.prompt("  \n", error));

    // A tool the agent asks leave for, and the leave given.
    CHECK(client.prompt("edit", error));
    CHECK(pump(client, [&]() { return client.permissions().size() == 1; }));
    CHECK(client.state() == AgentClient::State::Working);
    const AgentClient::Item* plan = lastOf(client, AgentClient::Item::Kind::Plan);
    CHECK(plan && plan->plan.size() == 2);
    CHECK(plan && plan->plan.size() == 2 && plan->plan[0].text == "Write the file" && plan->plan[0].status == "pending");
    CHECK(plan && plan->plan.size() == 2 && plan->plan[0].priority == "high");
    const AgentClient::Item* tool = lastOf(client, AgentClient::Item::Kind::Tool);
    CHECK(tool && tool->id == "call_1" && tool->title == "Write notes.txt" && tool->toolKind == "edit");
    CHECK(tool && tool->status == "pending");
    CHECK(tool && tool->locations.size() == 1 && tool->locations[0].path == "/project/notes.txt" && tool->locations[0].line == 3);
    CHECK(tool && tool->input.find("notes.txt") != std::string::npos);
    // The diff came with the question.
    CHECK(tool && tool->parts.size() == 1);
    if (tool && tool->parts.size() == 1)
    {
        CHECK(tool->parts[0].kind == AgentClient::ToolPart::Kind::Diff);
        CHECK(tool->parts[0].path == "/project/notes.txt" && tool->parts[0].oldText == "old" && tool->parts[0].text == "new");
        CHECK(!tool->parts[0].created);
    }
    if (client.permissions().size() == 1)
    {
        const AgentClient::Permission permission = client.permissions()[0];
        CHECK(permission.toolId == "call_1");
        CHECK(permission.choices.size() == 3);
        CHECK(permission.choices.size() == 3 && permission.choices[0].kind == "allow_once" && permission.choices[2].id == "reject");
        CHECK(!client.answerPermission(permission.key, "no such choice"));
        CHECK(!client.answerPermission(permission.key + 100, "allow"));
        CHECK(client.permissions().size() == 1);
        CHECK(client.answerPermission(permission.key, "allow"));
        CHECK(client.permissions().empty());
        CHECK(!client.answerPermission(permission.key, "allow"));
    }
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    tool = lastOf(client, AgentClient::Item::Kind::Tool);
    CHECK(tool && tool->status == "completed" && tool->title == "Write notes.txt");
    CHECK(tool && tool->parts.size() == 1 && tool->parts[0].kind == AgentClient::ToolPart::Kind::Text);
    CHECK(tool && tool->parts.size() == 1 && tool->parts[0].text == "wrote 3 bytes");
    plan = lastOf(client, AgentClient::Item::Kind::Plan);
    CHECK(plan && plan->plan.size() == 2 && plan->plan[0].status == "completed");
    int plans = 0;
    for (const AgentClient::Item& item : client.items())
    {
        plans += item.kind == AgentClient::Item::Kind::Plan ? 1 : 0;
    }
    CHECK(plans == 1);
    CHECK(client.items().back().kind == AgentClient::Item::Kind::Agent && client.items().back().text == "done");

    // The leave refused: a new tool and a plan of its own turn.
    CHECK(client.prompt("edit", error));
    CHECK(pump(client, [&]() { return client.permissions().size() == 1; }));
    if (client.permissions().size() == 1)
    {
        CHECK(client.permissions()[0].toolId == "call_2");
        CHECK(client.answerPermission(client.permissions()[0].key, "reject"));
    }
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    tool = lastOf(client, AgentClient::Item::Kind::Tool);
    CHECK(tool && tool->id == "call_2" && tool->status == "failed");
    CHECK(client.items().back().text == "refused");
    plans = 0;
    for (const AgentClient::Item& item : client.items())
    {
        plans += item.kind == AgentClient::Item::Kind::Plan ? 1 : 0;
    }
    CHECK(plans == 2);

    // Cancelled while the agent waits for leave: it is told so, and answered.
    CHECK(client.prompt("edit", error));
    CHECK(pump(client, [&]() { return client.permissions().size() == 1; }));
    client.cancel();
    CHECK(client.permissions().empty());
    CHECK(client.state() == AgentClient::State::Working);
    tool = lastOf(client, AgentClient::Item::Kind::Tool);
    CHECK(tool && tool->id == "call_3" && tool->status == "cancelled");
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.stopReason() == "cancelled");
    CHECK(client.items().back().text == "outcome=cancelled cancel=1");

    // Cancelled while a tool runs; what the agent tells of the tool afterwards is taken.
    CHECK(client.prompt("wait", error));
    CHECK(pump(client, [&]() {
        const AgentClient::Item* running = lastOf(client, AgentClient::Item::Kind::Tool);
        return running && running->id == "call_4" && running->status == "in_progress";
    }));
    client.cancel();
    client.cancel();
    tool = lastOf(client, AgentClient::Item::Kind::Tool);
    CHECK(tool && tool->status == "cancelled");
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.stopReason() == "cancelled");
    tool = lastOf(client, AgentClient::Item::Kind::Tool);
    CHECK(tool && tool->toolKind == "execute" && tool->status == "failed");
    client.cancel();
    CHECK(client.state() == AgentClient::State::Ready);

    // A question left open when the turn ends is void, and one asked with no turn running
    // is not shown: the agent is answered that both were cancelled.
    CHECK(turn(client, "askend"));
    CHECK(client.state() == AgentClient::State::Ready);
    client.update();
    CHECK(client.permissions().empty());
    CHECK(turn(client, "late"));
    sleepFor(100);
    client.update();
    CHECK(client.permissions().empty());
    CHECK(turn(client, "report"));
    CHECK(client.items().back().text == "late=cancelled answered=1");

    // What the agent was started with.
    CHECK(turn(client, "env"));
    const json seen = json::parse(client.items().back().text, nullptr, false);
    CHECK(seen.is_object());
    if (seen.is_object())
    {
        std::error_code ec;
        CHECK(std::filesystem::equivalent(std::filesystem::u8path(seen["cwd"].get<std::string>()), g_project, ec));
        CHECK(std::filesystem::equivalent(std::filesystem::u8path(seen["sessionCwd"].get<std::string>()), g_project, ec));
        CHECK(std::filesystem::u8path(seen["sessionCwd"].get<std::string>()).is_absolute());
        CHECK(seen["mcpServers"].is_array() && seen["mcpServers"].empty());
        CHECK(seen["arguments"] == json::array({"--agent", "basic"}));
        CHECK(seen["clientInfo"]["name"] == "mostly-harmless-editor");
        CHECK(seen["clientInfo"]["version"] == "1.2.3");
        const json& capabilities = seen["clientCapabilities"];
        CHECK(capabilities["session"]["configOptions"]["boolean"].is_object());
        CHECK(capabilities["session"]["notices"].is_object());
        // No files and no terminals of the editor's are offered.
        CHECK(!capabilities.contains("fs") && !capabilities.contains("terminal"));
    }

    // What is no message, or not of this conversation, changes nothing in it.
    const std::size_t count = client.items().size();
    CHECK(turn(client, "noise"));
    CHECK(client.state() == AgentClient::State::Ready);
    CHECK(client.items().size() == count + 3);
    if (client.items().size() == count + 3)
    {
        CHECK(client.items()[count].kind == AgentClient::Item::Kind::User);
        // The editor has no such call to offer: the agent is told so.
        CHECK(client.items()[count + 1].kind == AgentClient::Item::Kind::Agent && client.items()[count + 1].text == "fs=-32601");
        const AgentClient::Item& notice = client.items()[count + 2];
        CHECK(notice.kind == AgentClient::Item::Kind::Notice && notice.status == "warning");
        CHECK(notice.title == "MCP server unavailable" && notice.text == "Continuing without it.");
    }
    CHECK(client.usedTokens() == 53000 && client.contextTokens() == 200000);
    CHECK(pump(client, [&]() { return logHas(client, "warning: noisy"); }, 5000));
    CHECK(logHas(client, "this is not json"));
    CHECK(logHas(client, "[1, 2, 3]"));

    // A message of three million letters on one line.
    CHECK(turn(client, "big"));
    const std::string& longest = client.items().back().text;
    CHECK(longest.size() == 3000003 && longest.compare(3000000, 3, "END") == 0);
    CHECK(longest.find_first_not_of('x') == 3000000);

    // A turn the agent could not take, and one it ended early: the next one still goes.
    CHECK(turn(client, "error"));
    CHECK(client.state() == AgentClient::State::Ready);
    CHECK(client.items().back().kind == AgentClient::Item::Kind::Notice && client.items().back().status == "error");
    CHECK(client.items().back().text == "Internal error: boom");
    // How it ended is told, for who has more messages to send.
    CHECK(client.stopReason() == "error");
    CHECK(turn(client, "limit"));
    CHECK(client.stopReason() == "max_tokens");
    CHECK(client.items().back().kind == AgentClient::Item::Kind::Notice && client.items().back().status == "warning");
    CHECK(turn(client, "anything else"));
    CHECK(client.items().back().text == "echo: anything else");

    // What the editor tells of itself goes before the user's words, and is not shown.
    CHECK(turn(client, "pieces"));
    CHECK(client.items().back().text == "1 pieces, told: ");
    CHECK(client.prompt("pieces", error, "The node Player is selected."));
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.items().back().text == "2 pieces, told: The node Player is selected.");
    CHECK(client.items()[client.items().size() - 2].kind == AgentClient::Item::Kind::User);
    CHECK(client.items()[client.items().size() - 2].text == "pieces");
    CHECK(client.prompt("pieces", error, "  \n"));
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.items().back().text == "1 pieces, told: ");
    // A command of the agent's opens its message: nothing is told before it.
    CHECK(client.prompt("/pieces", error, "The node Player is selected."));
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.items().back().text == "1 pieces, told: ");
    CHECK(client.prompt("  /pieces now", error, "The node Player is selected."));
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(client.items().back().text == "1 pieces, told: ");
    CHECK(client.items()[client.items().size() - 2].text == "  /pieces now");

    // Files that go with the words. This agent said nothing of pictures: a picture goes as
    // a link to its file, as any other file does, after the words.
    {
        const std::filesystem::path picture = g_project / "a picture.png";
        const std::filesystem::path notes = g_project / "notes.txt";
        {
            std::ofstream out(picture, std::ios::binary);
            out << std::string("\x89PNG\r\n\x1a\n-not a real picture-", 28);
            std::ofstream words(notes, std::ios::binary);
            words << "notes";
        }
        CHECK(!client.takesImages());
        CHECK(AgentClient::imageType(picture) == "image/png" && AgentClient::imageType("a.JPG") == "image/jpeg" &&
              AgentClient::imageType("a.webp") == "image/webp" && AgentClient::imageType(notes).empty() && AgentClient::imageType("a.bmp").empty());
        CHECK(client.prompt("files", error, "The node Player is selected.", {{picture}, {notes}}));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
        const std::string answer = client.items().back().text;
        CHECK(answer.find("4 pieces [link a picture.png image/png file:///") == 0 && answer.find("a%20picture.png][link notes.txt - file:///") != std::string::npos);
        const AgentClient::Item& sent = client.items()[client.items().size() - 2];
        CHECK(sent.kind == AgentClient::Item::Kind::User && sent.text == "files" && (sent.attached == std::vector<std::string>{"a picture.png", "notes.txt"}));
        // With files the words may be none; with neither there is nothing to send.
        CHECK(client.prompt("", error, "", {{notes}}));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
        CHECK(client.items().back().text.find("1 pieces [link notes.txt") == 0);
        CHECK(!client.prompt("  ", error) && error == "There is nothing to send.");
        // A file that is not there stops the message: nothing of it is kept or sent.
        const std::size_t before = client.items().size();
        CHECK(!client.prompt("files", error, "", {{g_project / "no such file.png"}}) && error.find("no such file.png") != std::string::npos);
        CHECK(client.items().size() == before && client.state() == AgentClient::State::Ready);

        // An agent that takes pictures is given the picture whole, and a link for the file
        // that is none and for a picture too large to send.
        AgentClient seeing;
        CHECK(startReady(seeing, "images") && seeing.takesImages());
        const std::filesystem::path large = g_project / "large.png";
        {
            std::ofstream out(large, std::ios::binary);
            out << std::string(static_cast<std::size_t>(AgentClient::kMostImageBytes) + 1, 'x');
        }
        CHECK(seeing.prompt("files", error, "", {{picture}, {notes}, {large}}));
        CHECK(pump(seeing, [&]() { return seeing.state() == AgentClient::State::Ready; }));
        const std::string seen = seeing.items().back().text;
        // 28 bytes are 40 letters of base64.
        CHECK(seen.find("4 pieces [image image/png 40 letters file:///") == 0 && seen.find("][link notes.txt - ") != std::string::npos &&
              seen.find("][link large.png image/png ") != std::string::npos);
        seeing.stop();
        // Started again with the first agent's program, it no longer says it takes them.
        CHECK(startReady(seeing, "basic") && !seeing.takesImages());
        seeing.stop();
    }

    // A session of an earlier run is gone on with: the agent tells the conversation again,
    // the user's words with it, and then takes the next message as part of it.
    {
        const auto resumedWith = [&](AgentClient& other, const char* scenario, const char* session) {
            AgentClient::Settings settings = settingsFor(scenario);
            settings.resumeSession = session;
            std::string why;
            if (!other.start(settings, why))
            {
                return false;
            }
            return pump(other, [&]() { return other.state() == AgentClient::State::Ready || other.state() == AgentClient::State::Failed; });
        };
        // An agent that names no message. What the editor told with a message is not the
        // user's words, alone or in one piece with them; the words open a message, so two of
        // the user's one after the other are two; and a file goes with the words before it.
        {
            AgentClient plain;
            CHECK(resumedWith(plain, "keeps", "sess_plain"));
            CHECK(plain.resumed() && plain.items().size() == 3);
            if (plain.items().size() == 3)
            {
                using Kind = AgentClient::Item::Kind;
                CHECK(plain.items()[0].kind == Kind::User && plain.items()[0].text.compare(0, 12, "first words\n") == 0);
                CHECK(plain.items()[0].text.find("notes.txt") != std::string::npos && plain.items()[0].text.find("From the editor") == std::string::npos);
                CHECK(plain.items()[1].kind == Kind::User && plain.items()[1].text == "second words");
                CHECK(plain.items()[2].kind == Kind::Agent && plain.items()[2].text == "plain answer");
            }
            plain.stop();
        }
        AgentClient again;
        CHECK(resumedWith(again, "keeps", "sess_kept"));
        CHECK(again.state() == AgentClient::State::Ready && again.keepsSessions() && again.resumed() && again.sessionId() == "sess_kept");
        CHECK(again.items().size() == 5);
        if (again.items().size() == 5)
        {
            using Kind = AgentClient::Item::Kind;
            CHECK(again.items()[0].kind == Kind::User && again.items()[0].text == "an earlier question");
            CHECK(again.items()[1].kind == Kind::Thought && again.items()[2].kind == Kind::Agent && again.items()[2].text == "an earlier answer");
            CHECK(again.items()[3].kind == Kind::User && again.items()[3].text == "and another");
            CHECK(again.items()[4].kind == Kind::Agent && again.items()[4].text == "the last answer");
        }
        CHECK(!again.options().empty());
        // And the conversation goes on. The user's words of this run are shown once.
        CHECK(again.prompt("hello", error));
        CHECK(pump(again, [&]() { return again.state() == AgentClient::State::Ready; }));
        CHECK(again.items().size() == 5 + 4 && again.items()[5].kind == AgentClient::Item::Kind::User && again.items()[5].text == "hello");
        again.stop();

        // A session the agent no longer has: a new one, and a notice that says so. What
        // the agent told before it gave up is not kept.
        for (const char* gone : {"sess_gone", "sess_half"})
        {
            AgentClient fresh;
            CHECK(resumedWith(fresh, "keeps", gone));
            CHECK(fresh.state() == AgentClient::State::Ready && !fresh.resumed() && fresh.sessionId() == "sess_1");
            CHECK(fresh.items().size() == 1 && fresh.items()[0].kind == AgentClient::Item::Kind::Notice &&
                  fresh.items()[0].title == "A new conversation" && fresh.items()[0].text.find("Resource not found") != std::string::npos);
            fresh.stop();
        }
        // An agent that brings none back is not asked to: a new session, and a notice.
        AgentClient plain;
        CHECK(resumedWith(plain, "basic", "sess_kept"));
        CHECK(plain.state() == AgentClient::State::Ready && !plain.keepsSessions() && !plain.resumed() && plain.sessionId() == "sess_1");
        CHECK(plain.items().size() == 1 && plain.items()[0].title == "A new conversation" &&
              plain.items()[0].text.find("does not bring") != std::string::npos);
        plain.stop();
        // One that wants a sign-in first: the session is asked for again once it is given.
        AgentClient signedIn;
        {
            AgentClient::Settings settings = settingsFor("keeps-auth");
            settings.resumeSession = "sess_kept";
            std::string why;
            CHECK(signedIn.start(settings, why));
            CHECK(pump(signedIn, [&]() { return signedIn.state() == AgentClient::State::SignIn; }));
            CHECK(signedIn.items().empty());
            // The first try is refused by this agent, the second goes through.
            CHECK(signedIn.signIn("agent-login", why));
            CHECK(pump(signedIn, [&]() { return signedIn.state() == AgentClient::State::SignIn && !signedIn.error().empty(); }));
            CHECK(signedIn.signIn("agent-login", why));
            CHECK(pump(signedIn, [&]() { return signedIn.state() == AgentClient::State::Ready; }));
            CHECK(signedIn.resumed() && signedIn.sessionId() == "sess_kept" && signedIn.items().size() == 5);
            signedIn.stop();
        }
        // Without a session to go on with, such an agent begins a new one as any does.
        AgentClient newOne;
        CHECK(startReady(newOne, "keeps") && newOne.keepsSessions() && !newOne.resumed() && newOne.items().empty());
        newOne.stop();
    }

    // Options: the agent's answer is the whole list again, and one may go with another.
    CHECK(!client.setOption("model", "no such model"));
    CHECK(!client.setOption("no such option", "slow"));
    CHECK(!client.setOption("web", "slow"));
    CHECK(!client.setSwitch("model", true));
    CHECK(client.setOption("model", "slow"));
    CHECK(pump(client, [&]() {
        const AgentClient::Option* changed = optionOf(client, "model");
        return changed && changed->value == "slow";
    }));
    CHECK(optionOf(client, "thought") == nullptr);
    CHECK(client.options().size() == 3);
    CHECK(client.setSwitch("web", true));
    CHECK(pump(client, [&]() {
        const AgentClient::Option* changed = optionOf(client, "web");
        return changed && changed->on;
    }));
    // The agent changes one by itself.
    CHECK(turn(client, "mode"));
    mode = optionOf(client, "mode");
    CHECK(mode && mode->value == "code");

    // Asked to leave, it leaves by itself.
    std::error_code ec;
    std::filesystem::remove(g_project / "left.txt", ec);
    const Clock::time_point from = Clock::now();
    client.stop(10000);
    CHECK(since(from) < 5000);
    CHECK(client.state() == AgentClient::State::Stopped);
    CHECK(std::filesystem::exists(g_project / "left.txt"));
    CHECK(!client.prompt("hello", error));
    // The conversation is still there to read.
    CHECK(!client.items().empty());
    CHECK(!client.update());
}

void testStartedWith()
{
    // The MCP servers the agent is told of, the program's own variables, and a program that
    // writes its lines with a carriage return.
    AgentClient client;
    AgentClient::Settings settings = settingsFor("crlf");
    settings.launch.environment = {{"MH_AGENT_TEST", "set"}, {"PATH", g_self.parent_path().u8string()}};
    AgentClient::McpServer server;
    server.name = "editor";
    // By its name alone: the agent is given the whole path.
    server.command = g_self.filename().u8string();
    server.arguments = {"-m", "x y"};
    server.environment = {{"MH_EDITOR_PORT", "1313"}};
    settings.mcpServers.push_back(server);
    std::string error;
    CHECK(client.start(settings, error));
    CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
    CHECK(turn(client, "hello"));
    CHECK(client.items().size() == 4);
    CHECK(turn(client, "env"));
    const json seen = json::parse(client.items().back().text, nullptr, false);
    CHECK(seen.is_object());
    if (seen.is_object())
    {
        CHECK(seen["variable"] == "set");
        CHECK(seen["mcpServers"].is_array() && seen["mcpServers"].size() == 1);
        if (seen["mcpServers"].is_array() && seen["mcpServers"].size() == 1)
        {
            const json& told = seen["mcpServers"][0];
            std::error_code ec;
            CHECK(told["name"] == "editor");
            const std::filesystem::path command = std::filesystem::u8path(told["command"].get<std::string>());
            CHECK(command.is_absolute() && std::filesystem::equivalent(command, g_self, ec));
            CHECK(told["args"] == json::array({"-m", "x y"}));
            CHECK(told["env"].is_array() && told["env"].size() == 1);
            CHECK(told["env"].size() == 1 && told["env"][0]["name"] == "MH_EDITOR_PORT" && told["env"][0]["value"] == "1313");
            // A server over the standard streams has no kind in this version.
            CHECK(!told.contains("type"));
        }
    }

    // A server given by its whole path, as the editor gives its own: the agent's PATH, set
    // in its settings, need not have it.
    {
        AgentClient pathless;
        AgentClient::Settings apart = settingsFor("crlf");
        apart.launch.environment = {{"PATH", (g_project / "nothing here").u8string()}};
        AgentClient::McpServer whole = server;
        whole.command = g_self.u8string();
        apart.mcpServers.push_back(whole);
        CHECK(pathless.start(apart, error));
        CHECK(pump(pathless, [&]() { return pathless.state() == AgentClient::State::Ready; }));
        // By its name alone it is looked for in that PATH, and is not there.
        AgentClient named;
        apart.mcpServers[0].command = g_self.filename().u8string();
        CHECK(!named.start(apart, error) && error.find("editor") != std::string::npos);
    }

    // A server whose program is nowhere, and no project: nothing starts.
    AgentClient other;
    settings.mcpServers[0].command = "mh-no-such-program-for-the-tests";
    CHECK(!other.start(settings, error));
    CHECK(error.find("editor") != std::string::npos && error.find("mh-no-such-program-for-the-tests") != std::string::npos);
    CHECK(other.state() == AgentClient::State::Stopped);
    settings = settingsFor("basic");
    settings.project = g_project / "no such folder";
    CHECK(!other.start(settings, error) && !error.empty());
    settings = settingsFor("basic");
    settings.launch.program = "mh-no-such-program-for-the-tests";
    CHECK(!other.start(settings, error) && !error.empty());
    CHECK(other.state() == AgentClient::State::Stopped);
}

void testEnds()
{
    std::string error;
    {
        // The program ends in the middle of a turn: the state says so, with the code and
        // the last it wrote; and it can be started again.
        AgentClient client;
        CHECK(startReady(client, "basic"));
        CHECK(client.prompt("wait", error));
        CHECK(pump(client, [&]() { return lastOf(client, AgentClient::Item::Kind::Tool) != nullptr; }));
        client.cancel();
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
        CHECK(client.prompt("die", error));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Failed; }));
        CHECK(client.error().find("exit code 3") != std::string::npos);
        CHECK(client.error().find("fatal: boom") != std::string::npos);
        CHECK(logHas(client, "fatal: boom"));
        CHECK(!client.update());
        CHECK(!client.prompt("hello", error));
        CHECK(!client.items().empty());
        CHECK(startReady(client, "basic"));
        CHECK(client.error().empty());
        CHECK(client.items().empty() && client.log().empty());
        CHECK(turn(client, "hello"));
        CHECK(client.items().size() == 4);
    }
    {
        // A program that ends while one it started still holds its output open, and a tool
        // that was running when it did.
        AgentClient client;
        CHECK(startReady(client, "basic"));
        CHECK(turn(client, "spawn"));
        const long long started = std::atoll(client.items().back().text.c_str());
        CHECK(started > 0 && processRuns(started));
        CHECK(client.prompt("wait", error));
        CHECK(pump(client, [&]() { return lastOf(client, AgentClient::Item::Kind::Tool) != nullptr; }));
        client.cancel();
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
        CHECK(client.prompt("die", error));
        const Clock::time_point from = Clock::now();
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Failed; }));
        CHECK(since(from) < 5000);
        CHECK(client.error().find("exit code 3") != std::string::npos);
        // What it started went with it.
        bool gone = false;
        for (int tries = 0; tries < 300 && !gone; ++tries)
        {
            gone = !processRuns(started);
            if (!gone)
            {
                sleepFor(10);
            }
        }
        CHECK(gone);
    }
    {
        // Stopped: the agent leaves by itself, and what it started is ended.
        AgentClient client;
        CHECK(startReady(client, "basic"));
        CHECK(turn(client, "spawn"));
        const long long started = std::atoll(client.items().back().text.c_str());
        CHECK(started > 0 && processRuns(started));
        CHECK(client.prompt("wait", error));
        CHECK(pump(client, [&]() { return lastOf(client, AgentClient::Item::Kind::Tool) != nullptr; }));
        const Clock::time_point from = Clock::now();
        client.stop(3000);
        CHECK(since(from) < 2500);
        CHECK(client.state() == AgentClient::State::Stopped);
        // The tool that ran is not left running on the screen.
        const AgentClient::Item* tool = lastOf(client, AgentClient::Item::Kind::Tool);
        CHECK(tool && tool->status == "cancelled");
        bool gone = false;
        for (int tries = 0; tries < 300 && !gone; ++tries)
        {
            gone = !processRuns(started);
            if (!gone)
            {
                sleepFor(10);
            }
        }
        CHECK(gone);
    }
    {
        // A program that neither answers nor leaves is ended once its time is up.
        AgentClient client;
        CHECK(client.start(settingsFor("silent"), error));
        CHECK(!pump(client, [&]() { return client.state() != AgentClient::State::Starting; }, 300));
        const Clock::time_point from = Clock::now();
        client.stop(100);
        CHECK(since(from) < 4000);
        CHECK(client.state() == AgentClient::State::Stopped);
    }
    {
        // Let go of while it runs: the client's end takes the program with it.
        const Clock::time_point from = Clock::now();
        {
            AgentClient client;
            CHECK(client.start(settingsFor("silent"), error));
        }
        CHECK(since(from) < 5000);
    }
    {
        // Another version of the protocol.
        AgentClient client;
        CHECK(client.start(settingsFor("v2"), error));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Failed; }));
        CHECK(client.error().find("version 2") != std::string::npos);
        CHECK(client.sessionId().empty());
    }
    {
        // A program that is no agent: it ends at once, and the reason is at hand.
        AgentClient client;
        AgentClient::Settings settings = settingsFor("basic");
        settings.launch.arguments = {"--say", "not an agent"};
        CHECK(client.start(settings, error));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Failed; }));
        CHECK(client.error().find("exit code 5") != std::string::npos);
        // What it wrote in place of messages is kept.
        CHECK(logHas(client, "not an agent"));
    }
}

void testSignInAndModes()
{
    std::string error;
    {
        AgentClient client;
        CHECK(client.start(settingsFor("auth"), error));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::SignIn; }));
        CHECK(client.signInMethods().size() == 2);
        if (client.signInMethods().size() == 2)
        {
            CHECK(client.signInMethods()[0].id == "agent-login" && client.signInMethods()[0].type == "agent");
            CHECK(client.signInMethods()[0].name == "Agent login");
            CHECK(client.signInMethods()[1].type == "terminal");
        }
        CHECK(!client.prompt("hello", error));
        CHECK(!client.signIn("no such way", error) && !error.empty());
        // A sign-in done in a terminal is not this client's to carry out.
        CHECK(!client.signIn("terminal-login", error) && error.find("own program") != std::string::npos);
        CHECK(client.state() == AgentClient::State::SignIn);
        // The first try does not go through, and says so.
        CHECK(client.signIn("agent-login", error));
        CHECK(client.state() == AgentClient::State::Starting);
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::SignIn; }));
        CHECK(client.error().find("try again") != std::string::npos);
        CHECK(client.signIn("agent-login", error));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Ready; }));
        CHECK(client.error().empty());
        CHECK(!client.signIn("agent-login", error));
        CHECK(turn(client, "hello"));
        CHECK(client.items().size() == 4);
    }
    {
        // A sign-in wanted, and no way to do it from here.
        AgentClient client;
        CHECK(client.start(settingsFor("auth-none"), error));
        CHECK(pump(client, [&]() { return client.state() == AgentClient::State::Failed; }));
        CHECK(client.error().find("own program") != std::string::npos);
    }
    {
        // Modes of the older kind are an option like the others.
        AgentClient client;
        CHECK(startReady(client, "modes"));
        CHECK(client.options().size() == 1);
        const AgentClient::Option* mode = optionOf(client, "mode");
        CHECK(mode && mode->category == "mode" && mode->value == "ask" && mode->choices.size() == 2);
        CHECK(!client.setOption("mode", "no such mode"));
        CHECK(client.setOption("mode", "code"));
        CHECK(pump(client, [&]() {
            const AgentClient::Option* changed = optionOf(client, "mode");
            return changed && changed->value == "code";
        }));
        // The agent goes back by itself.
        CHECK(turn(client, "mode"));
        mode = optionOf(client, "mode");
        CHECK(mode && mode->value == "ask");
    }
}

void testSettings()
{
    using Arguments = std::vector<std::string>;
    // A line of arguments and back.
    CHECK(splitArguments("") == Arguments{});
    CHECK(splitArguments("   ") == Arguments{});
    CHECK(splitArguments("-y @scope/pkg@1.2.3") == (Arguments{"-y", "@scope/pkg@1.2.3"}));
    CHECK(splitArguments("  --acp   true ") == (Arguments{"--acp", "true"}));
    CHECK(splitArguments("--name \"two words\" last") == (Arguments{"--name", "two words", "last"}));
    CHECK(splitArguments("\"\" after") == (Arguments{"", "after"}));
    CHECK(splitArguments("pre\"in side\"post") == (Arguments{"prein sidepost"}));
    CHECK(splitArguments("\"say \\\"hi\\\"\"") == (Arguments{"say \"hi\""}));
    // A backslash is one, as in a path, but before a quote or another backslash inside quotes.
    CHECK(splitArguments("C:\\tools\\agent.exe \"C:\\my tools\\x\"") == (Arguments{"C:\\tools\\agent.exe", "C:\\my tools\\x"}));
    CHECK(splitArguments("\"unclosed quote") == (Arguments{"unclosed quote"}));
    const std::vector<Arguments> lists = {
        {},
        {"plain"},
        {"-y", "@scope/pkg"},
        {"two words", "", "quote\"inside", "back\\slash", "ends with\\", "tab\there"},
        {"C:\\Program Files\\agent\\agent.exe", "--flag=a b"},
    };
    for (const Arguments& list : lists)
    {
        CHECK(splitArguments(joinArguments(list)) == list);
    }
    CHECK(joinArguments({"-y", "@scope/pkg"}) == "-y @scope/pkg");
    CHECK(joinArguments({"two words"}) == "\"two words\"");

    // Variables, a line each.
    using Variables = std::vector<std::pair<std::string, std::string>>;
    CHECK(splitEnvironment("") == Variables{});
    CHECK(splitEnvironment("A=1\nB=two words\r\n\n  C = x=y \nnot a variable\n=no name\nA=3") ==
          (Variables{{"A", "3"}, {"B", "two words"}, {"C", " x=y "}}));
    CHECK(splitEnvironment(joinEnvironment({{"A", "1"}, {"B", ""}})) == (Variables{{"A", "1"}, {"B", ""}}));

    // The agents the editor knows: each has a name of its own and a command.
    const std::vector<AgentProfile>& known = knownAgents();
    CHECK(known.size() >= 6);
    for (std::size_t index = 0; index < known.size(); ++index)
    {
        CHECK(!known[index].name.empty() && !known[index].command.empty());
        for (std::size_t other = 0; other < index; ++other)
        {
            CHECK(known[other].name != known[index].name);
        }
    }

    // Written and read back.
    AgentSettings settings;
    settings.agents.push_back(known[0]);
    AgentProfile own;
    own.name = "Mine";
    own.command = "C:\\tools\\agent.exe";
    own.arguments = {"--acp", "two words"};
    own.environment = {{"KEY", "value"}, {"OTHER", ""}};
    settings.agents.push_back(own);
    settings.chosen = "Mine";
    const AgentSettings back = agentSettingsFromJson(json::parse(agentSettingsToJson(settings).dump()));
    CHECK(back.agents.size() == 2 && back.chosen == "Mine");
    if (back.agents.size() == 2)
    {
        CHECK(back.agents[0].name == known[0].name && back.agents[0].command == known[0].command);
        CHECK(back.agents[0].arguments == known[0].arguments && back.agents[0].environment.empty());
        CHECK(back.agents[1].command == own.command && back.agents[1].arguments == own.arguments);
        CHECK(back.agents[1].environment == own.environment);
    }
    CHECK(back.current() && back.current()->name == "Mine");

    // What is not well formed is left out, and the rest is taken.
    CHECK(agentSettingsFromJson(json()).agents.empty());
    CHECK(agentSettingsFromJson(json::array()).agents.empty());
    CHECK(agentSettingsFromJson(json::parse("{\"agents\": 3, \"chosen\": 4}")).agents.empty());
    const AgentSettings partial = agentSettingsFromJson(json::parse(R"({
        "agents": [
            {"name": "A", "command": "a", "arguments": ["x", 3, "y"], "environment": {"K": "v", "N": 1}},
            {"name": "A", "command": "second of the name"},
            {"name": "", "command": "no name"},
            {"name": "No command"},
            "not an agent",
            {"name": " B ", "command": " b ", "arguments": "not a list", "environment": []}
        ],
        "chosen": "gone"
    })"));
    CHECK(partial.agents.size() == 2);
    if (partial.agents.size() == 2)
    {
        CHECK(partial.agents[0].name == "A" && partial.agents[0].command == "a");
        CHECK(partial.agents[0].arguments == (Arguments{"x", "y"}));
        CHECK(partial.agents[0].environment == (Variables{{"K", "v"}}));
        CHECK(partial.agents[1].name == "B" && partial.agents[1].command == "b" && partial.agents[1].arguments.empty());
    }
    // A chosen agent that is gone gives way to the first; none at all is no agent.
    CHECK(partial.chosen == "A" && partial.current() && partial.current()->name == "A");
    CHECK(AgentSettings().current() == nullptr);

    // A name no other agent has.
    CHECK(partial.freeName("C") == "C");
    CHECK(partial.freeName("A") == "A 2");
    CHECK(partial.freeName("  ") == "Agent");
    AgentSettings crowded = partial;
    AgentProfile second;
    second.name = "A 2";
    second.command = "a";
    crowded.agents.push_back(second);
    CHECK(crowded.freeName("A") == "A 3");
    CHECK(crowded.find("A 2") != nullptr && crowded.find("nobody") == nullptr);

    // A name is kept as it is read back: without the blanks round it. One that would be
    // another agent's once read, or nothing, is not taken.
    {
        AgentSettings named = crowded;
        named.chosen = "A";
        CHECK(named.rename("A", "  Claude \t") == "Claude" && named.find("Claude") && !named.find("A"));
        CHECK(named.chosen == "Claude");
        CHECK(named.rename("A 2", "Claude ") == "A 2" && named.find("A 2") && named.agents.size() == 3);
        CHECK(named.rename("A 2", "   ") == "A 2");
        CHECK(named.rename("A 2", " A 2 ") == "A 2" && named.chosen == "Claude");
        CHECK(named.rename("nobody", "X") == "nobody" && !named.find("X"));
        const AgentSettings reread = agentSettingsFromJson(agentSettingsToJson(named));
        CHECK(reread.agents.size() == 3 && reread.chosen == "Claude" && reread.current() && reread.current()->name == "Claude");
        CHECK(trimmedAgentText("  npx \r\n") == "npx" && trimmedAgentText(" \t").empty());
    }

    // Two editors with the same file: what each writes keeps what the other did.
    {
        const auto agent = [](const std::string& name, const std::string& command) {
            AgentProfile made;
            made.name = name;
            made.command = command;
            return made;
        };
        const auto names = [](const AgentSettings& settings) {
            std::string all;
            for (const AgentProfile& entry : settings.agents)
            {
                all += (all.empty() ? "" : ",") + entry.name + "=" + entry.command;
            }
            return all;
        };
        AgentSettings base;
        base.agents = {agent("Claude", "npx"), agent("Codex", "npx"), agent("Goose", "goose")};
        base.chosen = "Claude";
        // The other added one and this one only chose another: both stay.
        AgentSettings mine = base;
        mine.chosen = "Codex";
        AgentSettings theirs = base;
        theirs.agents.push_back(agent("Gemini", "gemini"));
        AgentSettings merged = mergeAgentSettings(base, mine, theirs);
        CHECK(names(merged) == "Claude=npx,Codex=npx,Goose=goose,Gemini=gemini" && merged.chosen == "Codex");
        // Each added one; each changed another; each took another out.
        mine = base;
        mine.agents.push_back(agent("Kiro", "kiro-cli"));
        mine.agents[0].command = "claude-here";
        mine.agents.erase(mine.agents.begin() + 2);
        theirs = base;
        theirs.agents.push_back(agent("Gemini", "gemini"));
        theirs.agents[1].command = "codex-there";
        theirs.agents.erase(theirs.agents.begin());
        theirs.chosen = "Gemini";
        merged = mergeAgentSettings(base, mine, theirs);
        // Claude was changed here, so it stays though the other took it out; Codex is as the
        // other left it; Goose, taken out here, stays out; both new ones are there.
        CHECK(names(merged) == "Claude=claude-here,Codex=codex-there,Kiro=kiro-cli,Gemini=gemini");
        CHECK(merged.chosen == "Claude");
        // Taken out by the other and untouched here: gone, and with it this one's choice.
        mine = base;
        theirs = base;
        theirs.agents.erase(theirs.agents.begin());
        theirs.chosen = "Goose";
        merged = mergeAgentSettings(base, mine, theirs);
        CHECK(names(merged) == "Codex=npx,Goose=goose" && merged.chosen == "Goose");
        // Renamed here: the old name does not come back from the other's copy.
        mine = base;
        CHECK(mine.rename("Goose", "Honk") == "Honk");
        merged = mergeAgentSettings(base, mine, base);
        CHECK(names(merged) == "Claude=npx,Codex=npx,Honk=goose");
        // Both added one of the same name: this one's.
        mine = base;
        mine.agents.push_back(agent("Vibe", "vibe-here"));
        theirs = base;
        theirs.agents.push_back(agent("Vibe", "vibe-there"));
        merged = mergeAgentSettings(base, mine, theirs);
        CHECK(names(merged) == "Claude=npx,Codex=npx,Goose=goose,Vibe=vibe-here");
        // Nothing changed anywhere, and nothing at all.
        CHECK(names(mergeAgentSettings(base, base, base)) == names(base));
        CHECK(mergeAgentSettings(AgentSettings(), AgentSettings(), AgentSettings()).agents.empty());
        CHECK(sameAgent(base.agents[0], base.agents[0]) && !sameAgent(base.agents[0], base.agents[1]));
        // An agent whose variables were written in no order of names: the file gives them
        // back by name, and that is no change of this editor's. What another editor made of
        // the agent is taken.
        mine = base;
        mine.agents[0].environment = {{"ZED", "1"}, {"ALPHA", "2"}};
        const AgentSettings written = agentSettingsFromJson(agentSettingsToJson(mine));
        CHECK(written.agents.size() == 3 && written.agents[0].environment.size() == 2 && written.agents[0].environment[0].first == "ALPHA");
        CHECK(sameAgent(mine.agents[0], written.agents[0]));
        theirs = written;
        theirs.agents[0].command = "claude-there";
        merged = mergeAgentSettings(written, mine, theirs);
        CHECK(names(merged) == "Claude=claude-there,Codex=npx,Goose=goose");
        // A variable with another value is another agent.
        AgentProfile other = mine.agents[0];
        other.environment = {{"ALPHA", "2"}, {"ZED", "3"}};
        CHECK(!sameAgent(mine.agents[0], other));
    }
}

int runTests(const std::vector<std::string>& arguments)
{
    // A failed check is on the screen at once, whatever happens to the run after it.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    g_self = selfPath(arguments[0]);
    std::error_code ec;
    g_project = std::filesystem::temp_directory_path(ec) / "mh-agent-tests" / "the project";
    std::filesystem::remove_all(g_project.parent_path(), ec);
    std::filesystem::create_directories(g_project, ec);
    g_project = std::filesystem::canonical(g_project, ec);
    if (ec || g_project.empty())
    {
        std::printf("AgentTests could not make its folder\n");
        return 1;
    }

    testSettings();
    testProcess();
    testHandshakeAndTurns();
    testStartedWith();
    testEnds();
    testSignInAndModes();

    std::filesystem::remove_all(g_project.parent_path(), ec);
    if (g_failed > 0)
    {
        std::printf("AgentTests failed: %d of %d checks\n", g_failed, g_checked);
        return 1;
    }
    std::printf("AgentTests passed\n");
    return 0;
}

int run(const std::vector<std::string>& arguments)
{
    if (arguments.size() > 1 && arguments[1] == "--agent")
    {
        return runAgent(arguments);
    }
    if (arguments.size() > 1 && arguments[1] == "--echo")
    {
        return runEcho();
    }
    if (arguments.size() > 1 && arguments[1] == "--arguments")
    {
        return runArguments(arguments);
    }
    if (arguments.size() > 1 && arguments[1] == "--sleep")
    {
        sleepFor(60000);
        return 0;
    }
    if (arguments.size() > 2 && arguments[1] == "--say")
    {
        std::printf("%s\n", arguments[2].c_str());
        return 5;
    }
    return runTests(arguments);
}
} // namespace

#ifdef _WIN32
int wmain(int argc, wchar_t** argv)
{
    std::vector<std::string> arguments;
    for (int index = 0; index < argc; ++index)
    {
        arguments.push_back(narrow(argv[index]));
    }
    return run(arguments);
}
#else
int main(int argc, char** argv)
{
    return run(std::vector<std::string>(argv, argv + argc));
}
#endif
