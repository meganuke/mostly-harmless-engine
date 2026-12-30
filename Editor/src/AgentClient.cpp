#include "AgentClient.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstring>
#include <fstream>
#include <iterator>
#include <system_error>

namespace
{
using json = nlohmann::json;

constexpr int kProtocolVersion = 1;
// A longer line ends the conversation: no message comes near it.
constexpr std::size_t kLongestLine = 64u * 1024u * 1024u;
constexpr std::size_t kLogLines = 200;
constexpr std::size_t kLogLineLength = 2000;
constexpr std::size_t kLogWaiting = 1000;
constexpr std::size_t kToolInputLength = 64u * 1024u;
// How long the output of a program that has ended is still read before the end is taken as
// such: what it wrote last is in the pipe, and a program it started may hold the pipe open.
constexpr std::chrono::milliseconds kOutputAfterExit(250);
// The protocol's error codes this client reads or sends.
constexpr int kAuthenticationRequired = -32000;
constexpr int kMethodNotFound = -32601;

const json kNoParams = json::object();

// A member that is there and is not null.
const json* member(const json& object, const char* key)
{
    if (!object.is_object())
    {
        return nullptr;
    }
    const auto found = object.find(key);
    if (found == object.end() || found->is_null())
    {
        return nullptr;
    }
    return &*found;
}

// A member's text; nothing when it is not text.
std::string text(const json& object, const char* key)
{
    const json* found = member(object, key);
    if (!found || !found->is_string())
    {
        return {};
    }
    return found->get<std::string>();
}

// Bytes as the text a JSON message carries them in.
std::string base64(const std::string& bytes)
{
    static const char kLetters[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    for (std::size_t at = 0; at < bytes.size(); at += 3)
    {
        const unsigned a = static_cast<unsigned char>(bytes[at]);
        const unsigned b = at + 1 < bytes.size() ? static_cast<unsigned char>(bytes[at + 1]) : 0u;
        const unsigned c = at + 2 < bytes.size() ? static_cast<unsigned char>(bytes[at + 2]) : 0u;
        out.push_back(kLetters[a >> 2]);
        out.push_back(kLetters[((a & 3u) << 4) | (b >> 4)]);
        out.push_back(at + 1 < bytes.size() ? kLetters[((b & 15u) << 2) | (c >> 6)] : '=');
        out.push_back(at + 2 < bytes.size() ? kLetters[c & 63u] : '=');
    }
    return out;
}

// A file's place as an address: file:///C:/folder/a%20name.png.
std::string fileUri(const std::filesystem::path& file)
{
    std::error_code ec;
    std::filesystem::path whole = std::filesystem::absolute(file, ec);
    if (ec)
    {
        whole = file;
    }
    const std::string path = whole.lexically_normal().generic_u8string();
    std::string uri = path.empty() || path[0] != '/' ? "file:///" : "file://";
    static const char kHex[] = "0123456789ABCDEF";
    for (const char letter : path)
    {
        const unsigned char c = static_cast<unsigned char>(letter);
        if (std::isalnum(c) || c == '/' || c == ':' || c == '-' || c == '_' || c == '.' || c == '~')
        {
            uri.push_back(letter);
        }
        else
        {
            uri.push_back('%');
            uri.push_back(kHex[c >> 4]);
            uri.push_back(kHex[c & 15u]);
        }
    }
    return uri;
}

// One line, whatever bytes the text holds.
std::string dumped(const json& value)
{
    return value.dump(-1, ' ', false, json::error_handler_t::replace);
}

// A content block as the text a panel shows.
std::string blockText(const json& block)
{
    const std::string type = text(block, "type");
    if (type == "text")
    {
        return text(block, "text");
    }
    if (type == "resource_link")
    {
        const std::string uri = text(block, "uri");
        std::string name = text(block, "title");
        if (name.empty())
        {
            name = text(block, "name");
        }
        return "[" + (name.empty() ? uri : name) + "](" + uri + ")";
    }
    if (type == "resource")
    {
        const json* resource = member(block, "resource");
        if (!resource)
        {
            return {};
        }
        const std::string uri = text(*resource, "uri");
        const std::string body = text(*resource, "text");
        if (body.empty())
        {
            return "[" + uri + "](" + uri + ")";
        }
        return uri.empty() ? body : uri + "\n" + body;
    }
    if (type == "image")
    {
        return "[image]";
    }
    if (type == "audio")
    {
        return "[audio]";
    }
    return {};
}

int errorCode(const json& error)
{
    const json* code = member(error, "code");
    return (code && code->is_number_integer()) ? code->get<int>() : 0;
}

std::string errorText(const json& error)
{
    std::string message = text(error, "message");
    if (const json* data = member(error, "data"))
    {
        std::string more;
        if (data->is_string())
        {
            more = data->get<std::string>();
        }
        else
        {
            more = text(*data, "details");
            if (more.empty())
            {
                more = text(*data, "message");
            }
        }
        if (!more.empty() && more != message)
        {
            message = message.empty() ? more : message + ": " + more;
        }
    }
    if (message.empty())
    {
        message = "error " + std::to_string(errorCode(error));
    }
    return message;
}

bool isPathVariable(const std::string& name)
{
#ifdef _WIN32
    // Windows takes the names of variables without case.
    return name.size() == 4 && (name[0] == 'P' || name[0] == 'p') && (name[1] == 'A' || name[1] == 'a') &&
           (name[2] == 'T' || name[2] == 't') && (name[3] == 'H' || name[3] == 'h');
#else
    return name == "PATH";
#endif
}

json cancelledOutcome()
{
    json result = json::object();
    result["outcome"]["outcome"] = "cancelled";
    return result;
}

// Lines out of what a stream gave, a piece at a time.
class LineSplitter
{
public:
    // Calls line(begin, length) for each whole line in what there is so far.
    template <typename Line>
    void add(const char* data, std::size_t size, const Line& line)
    {
        m_buffer.append(data, size);
        std::size_t begin = 0;
        for (;;)
        {
            const std::size_t newline = m_buffer.find('\n', std::max(begin, m_scanned));
            if (newline == std::string::npos)
            {
                break;
            }
            line(m_buffer.data() + begin, newline - begin);
            begin = newline + 1;
            m_scanned = begin;
        }
        m_buffer.erase(0, begin);
        // What is left has no line end: the next search begins after it.
        m_scanned = m_buffer.size();
    }

    // What came last with no line end.
    template <typename Line>
    void finish(const Line& line)
    {
        if (!m_buffer.empty())
        {
            line(m_buffer.data(), m_buffer.size());
        }
        m_buffer.clear();
        m_scanned = 0;
    }

    std::size_t waiting() const { return m_buffer.size(); }

private:
    std::string m_buffer;
    std::size_t m_scanned = 0;
};

// A line without the blanks round it.
void trimLine(const char*& begin, std::size_t& length)
{
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    while (length > 0 && blank(begin[length - 1]))
    {
        --length;
    }
    while (length > 0 && blank(*begin))
    {
        ++begin;
        --length;
    }
}
} // namespace

AgentClient::~AgentClient()
{
    stop();
}

bool AgentClient::start(const Settings& settings, std::string& error)
{
    stop(0);
    error.clear();

    std::error_code ec;
    if (settings.project.empty() || !settings.project.is_absolute() ||
        !std::filesystem::is_directory(settings.project, ec))
    {
        error = "The agent works in a project's folder, and none was given.";
        return false;
    }
    Settings taken = settings;
    if (taken.launch.directory.empty())
    {
        taken.launch.directory = taken.project;
    }
    std::string pathList;
    for (const auto& [name, value] : taken.launch.environment)
    {
        if (isPathVariable(name))
        {
            pathList = value;
        }
    }
    for (McpServer& server : taken.mcpServers)
    {
        const std::filesystem::path program = AgentProcess::findProgram(server.command, taken.project, pathList);
        if (program.empty())
        {
            error = "Could not find \"" + server.command + "\", the program of the MCP server \"" + server.name +
                    "\". Give its full path, or put its folder in PATH.";
            return false;
        }
        server.command = program.u8string();
    }
    if (!m_process.start(taken.launch, error))
    {
        return false;
    }

    m_settings = std::move(taken);
    m_error.clear();
    m_agentName.clear();
    m_takesImages = false;
    m_keepsSessions = false;
    m_resumed = false;
    m_loading = false;
    m_toldOpens = false;
    m_resumeTried = false;
    m_agentVersion.clear();
    m_sessionId.clear();
    m_stopReason.clear();
    m_items.clear();
    m_permissions.clear();
    m_waitingPermissions.clear();
    m_options.clear();
    m_commands.clear();
    m_signInMethods.clear();
    m_log.clear();
    m_usedTokens = 0;
    m_contextTokens = 0;
    m_modesAsOption = false;
    m_cancelling = false;
    m_exitSeen = false;
    m_pending.clear();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_inbox.clear();
        m_logInbox.clear();
        m_outbox.clear();
        m_outputEnded = false;
        m_outputTooLong = false;
        m_writeFailed = false;
        m_closeInput = false;
        m_inputClosed = false;
        m_quitWriter = false;
    }
    m_reader = std::thread([this]() { readLoop(); });
    m_errorReader = std::thread([this]() { errorLoop(); });
    m_writer = std::thread([this]() { writeLoop(); });
    ++m_revision;
    setState(State::Starting);

    // What this side can do beyond the least: switches among the options, and notices.
    // No files and no terminals of the editor's are offered: the agent uses its own.
    json capabilities = json::object();
    capabilities["session"]["configOptions"]["boolean"] = json::object();
    capabilities["session"]["notices"] = json::object();
    json info = json::object();
    info["name"] = "mostly-harmless-editor";
    info["title"] = "Mostly Harmless Editor";
    info["version"] = m_settings.clientVersion.empty() ? std::string("0") : m_settings.clientVersion;
    json params = json::object();
    params["protocolVersion"] = kProtocolVersion;
    params["clientCapabilities"] = std::move(capabilities);
    params["clientInfo"] = std::move(info);
    request("initialize", std::move(params), Call::Initialize);
    return true;
}

void AgentClient::stop(int graceMilliseconds)
{
    if (m_process.started())
    {
        if (graceMilliseconds > 0)
        {
            {
                std::lock_guard<std::mutex> lock(m_mutex);
                m_closeInput = true;
            }
            m_outboxSignal.notify_all();
            m_process.wait(graceMilliseconds);
        }
        int code = 0;
        endProgram(code);
    }
    m_pending.clear();
    closeTurn();
    setState(State::Stopped);
}

bool AgentClient::update()
{
    if (!m_process.started())
    {
        return false;
    }
    const unsigned before = m_revision;
    std::vector<json> messages;
    std::vector<std::string> lines;
    bool ended = false;
    bool tooLong = false;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        messages.swap(m_inbox);
        lines.swap(m_logInbox);
        // The reader says so last: every message it read is already in hand.
        ended = m_outputEnded || m_writeFailed;
        tooLong = m_outputTooLong;
    }
    if (!ended)
    {
        int code = 0;
        if (!m_process.exited(code))
        {
            m_exitSeen = false;
        }
        else if (!m_exitSeen)
        {
            m_exitSeen = true;
            m_exitSeenAt = std::chrono::steady_clock::now();
        }
        else if (std::chrono::steady_clock::now() - m_exitSeenAt >= kOutputAfterExit)
        {
            ended = true;
        }
    }
    takeLog(lines);
    for (const json& message : messages)
    {
        handle(message);
        if (!m_process.started())
        {
            break;
        }
    }
    if (m_process.started() && ended)
    {
        // A program on its way out has a moment to end by itself, so that its code is known.
        m_process.wait(100);
        int code = 0;
        const bool byItself = endProgram(code);
        std::string why;
        if (tooLong)
        {
            why = "The agent's program sent a line too long to be a message.";
        }
        else if (byItself)
        {
            why = "The agent's program ended (exit code " + std::to_string(code) + ").";
        }
        else
        {
            why = "The agent's program stopped talking to the editor.";
        }
        for (auto line = m_log.rbegin(); line != m_log.rend(); ++line)
        {
            if (line->find_first_not_of(" \t") != std::string::npos)
            {
                why += " " + *line;
                break;
            }
        }
        fail(why);
    }
    return m_revision != before;
}

std::string AgentClient::imageType(const std::filesystem::path& file)
{
    std::string extension = file.extension().u8string();
    std::transform(extension.begin(), extension.end(), extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (extension == ".png")
    {
        return "image/png";
    }
    if (extension == ".jpg" || extension == ".jpeg")
    {
        return "image/jpeg";
    }
    if (extension == ".gif")
    {
        return "image/gif";
    }
    if (extension == ".webp")
    {
        return "image/webp";
    }
    return {};
}

bool AgentClient::prompt(const std::string& words, std::string& error, const std::string& note, const std::vector<Attachment>& files)
{
    error.clear();
    if (m_state != State::Ready)
    {
        error = m_state == State::Working ? "The agent is still answering." : "The agent is not ready.";
        return false;
    }
    const std::size_t first = words.find_first_not_of(" \t\r\n");
    if (first == std::string::npos && files.empty())
    {
        error = "There is nothing to send.";
        return false;
    }
    // The files first, so that one that cannot be read stops the message before any of it
    // is kept or sent.
    json blocks = json::array();
    std::vector<std::string> names;
    for (const Attachment& attachment : files)
    {
        std::error_code ec;
        const std::uintmax_t size = std::filesystem::file_size(attachment.file, ec);
        if (ec || !std::filesystem::is_regular_file(attachment.file, ec))
        {
            error = "The file is not there: " + attachment.file.u8string();
            return false;
        }
        const std::string name = attachment.file.filename().u8string();
        const std::string type = imageType(attachment.file);
        json block = json::object();
        if (m_takesImages && !type.empty() && size <= kMostImageBytes)
        {
            std::ifstream in(attachment.file, std::ios::binary);
            const std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            if (!in.good() && !in.eof())
            {
                error = "The file could not be read: " + attachment.file.u8string();
                return false;
            }
            block["type"] = "image";
            block["mimeType"] = type;
            block["data"] = base64(bytes);
            block["uri"] = fileUri(attachment.file);
        }
        else
        {
            // Every agent takes a link: it reads the file by itself, if it can.
            block["type"] = "resource_link";
            block["uri"] = fileUri(attachment.file);
            block["name"] = name;
            if (!type.empty())
            {
                block["mimeType"] = type;
            }
            block["size"] = size;
        }
        blocks.push_back(std::move(block));
        names.push_back(name);
    }
    m_items.emplace_back();
    m_items.back().kind = Item::Kind::User;
    m_items.back().text = words;
    m_items.back().attached = std::move(names);
    for (const Attachment& attachment : files)
    {
        m_items.back().attachedFiles.push_back(attachment.file);
    }

    json params = json::object();
    params["sessionId"] = m_sessionId;
    params["prompt"] = json::array();
    // A command is told from other words by the '/' the message begins with: nothing goes
    // before it.
    const bool command = first != std::string::npos && words[first] == '/';
    const std::string none;
    for (const std::string* piece : {command ? &none : &note, &words})
    {
        if (piece->find_first_not_of(" \t\r\n") == std::string::npos)
        {
            continue;
        }
        json block = json::object();
        block["type"] = "text";
        block["text"] = *piece;
        params["prompt"].push_back(std::move(block));
    }
    for (json& block : blocks)
    {
        params["prompt"].push_back(std::move(block));
    }
    request("session/prompt", std::move(params), Call::Prompt);
    m_stopReason.clear();
    m_cancelling = false;
    ++m_revision;
    setState(State::Working);
    return true;
}

void AgentClient::cancel()
{
    if (m_state != State::Working || m_cancelling)
    {
        return;
    }
    m_cancelling = true;
    json params = json::object();
    params["sessionId"] = m_sessionId;
    notify("session/cancel", std::move(params));
    closeTurn();
    ++m_revision;
}

bool AgentClient::answerPermission(int key, const std::string& choiceId)
{
    for (std::size_t index = 0; index < m_permissions.size(); ++index)
    {
        if (m_permissions[index].key != key)
        {
            continue;
        }
        const std::vector<PermissionChoice>& choices = m_permissions[index].choices;
        const bool offered = std::any_of(choices.begin(), choices.end(), [&](const PermissionChoice& choice) {
            return choice.id == choiceId;
        });
        if (!offered)
        {
            return false;
        }
        json result = json::object();
        result["outcome"]["outcome"] = "selected";
        result["outcome"]["optionId"] = choiceId;
        respond(m_waitingPermissions[index].requestId, std::move(result));
        m_permissions.erase(m_permissions.begin() + static_cast<std::ptrdiff_t>(index));
        m_waitingPermissions.erase(m_waitingPermissions.begin() + static_cast<std::ptrdiff_t>(index));
        ++m_revision;
        return true;
    }
    return false;
}

bool AgentClient::setOption(const std::string& id, const std::string& value)
{
    if (m_state != State::Ready && m_state != State::Working)
    {
        return false;
    }
    const Option* option = findOption(id);
    if (!option || option->toggle)
    {
        return false;
    }
    const bool offered = std::any_of(option->choices.begin(), option->choices.end(), [&](const Choice& choice) {
        return choice.value == value;
    });
    if (!offered)
    {
        return false;
    }
    json params = json::object();
    params["sessionId"] = m_sessionId;
    if (m_modesAsOption)
    {
        params["modeId"] = value;
        request("session/set_mode", std::move(params), Call::SetMode, value);
        return true;
    }
    params["configId"] = id;
    params["value"] = value;
    request("session/set_config_option", std::move(params), Call::SetOption);
    return true;
}

bool AgentClient::setSwitch(const std::string& id, bool on)
{
    if (m_state != State::Ready && m_state != State::Working)
    {
        return false;
    }
    const Option* option = findOption(id);
    if (!option || !option->toggle)
    {
        return false;
    }
    json params = json::object();
    params["sessionId"] = m_sessionId;
    params["configId"] = id;
    params["type"] = "boolean";
    params["value"] = on;
    request("session/set_config_option", std::move(params), Call::SetOption);
    return true;
}

bool AgentClient::signIn(const std::string& methodId, std::string& error)
{
    error.clear();
    if (m_state != State::SignIn)
    {
        error = "The agent did not ask for a sign-in.";
        return false;
    }
    const auto method = std::find_if(m_signInMethods.begin(), m_signInMethods.end(), [&](const SignInMethod& known) {
        return known.id == methodId;
    });
    if (method == m_signInMethods.end())
    {
        error = "The agent offers no such way to sign in.";
        return false;
    }
    if (method->type != "agent")
    {
        error = "This way to sign in is done in the agent's own program. Sign in there, then start the agent again.";
        return false;
    }
    json params = json::object();
    params["methodId"] = methodId;
    request("authenticate", std::move(params), Call::Authenticate);
    m_error.clear();
    setState(State::Starting);
    return true;
}

void AgentClient::send(const json& message)
{
    std::string line = dumped(message);
    line.push_back('\n');
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_writeFailed || m_quitWriter)
        {
            return;
        }
        m_outbox.push_back(std::move(line));
    }
    m_outboxSignal.notify_all();
}

void AgentClient::request(const char* method, json params, Call call, std::string detail)
{
    const int id = ++m_nextRequest;
    Pending pending;
    pending.call = call;
    pending.detail = std::move(detail);
    m_pending[id] = std::move(pending);
    json message = json::object();
    message["jsonrpc"] = "2.0";
    message["id"] = id;
    message["method"] = method;
    message["params"] = std::move(params);
    send(message);
}

void AgentClient::notify(const char* method, json params)
{
    json message = json::object();
    message["jsonrpc"] = "2.0";
    message["method"] = method;
    message["params"] = std::move(params);
    send(message);
}

void AgentClient::respond(const json& id, json result)
{
    json message = json::object();
    message["jsonrpc"] = "2.0";
    message["id"] = id;
    message["result"] = std::move(result);
    send(message);
}

void AgentClient::respondError(const json& id, int code, const char* why)
{
    json message = json::object();
    message["jsonrpc"] = "2.0";
    message["id"] = id;
    message["error"]["code"] = code;
    message["error"]["message"] = why;
    send(message);
}

void AgentClient::handle(const json& message)
{
    const json* id = member(message, "id");
    const std::string method = text(message, "method");
    if (!method.empty())
    {
        const json* given = member(message, "params");
        const json& params = given ? *given : kNoParams;
        if (id)
        {
            handleRequest(method, *id, params);
            return;
        }
        if (method != "session/update")
        {
            return;
        }
        // One session a program: an update that names another is not of this conversation.
        const std::string session = text(params, "sessionId");
        if (!m_sessionId.empty() && !session.empty() && session != m_sessionId)
        {
            return;
        }
        if (const json* update = member(params, "update"))
        {
            handleUpdate(*update);
        }
        return;
    }
    if (!id || !id->is_number_integer())
    {
        return;
    }
    const auto found = m_pending.find(id->get<int>());
    if (found == m_pending.end())
    {
        return;
    }
    const Pending pending = found->second;
    m_pending.erase(found);
    if (const json* error = member(message, "error"))
    {
        handleError(pending, *error);
        return;
    }
    const json* result = member(message, "result");
    handleResult(pending, result ? *result : kNoParams);
}

void AgentClient::handleRequest(const std::string& method, const json& id, const json& params)
{
    if (method != "session/request_permission")
    {
        // The editor offers the agent nothing else to call.
        respondError(id, kMethodNotFound, "Method not found");
        return;
    }
    const std::string session = text(params, "sessionId");
    const json* tool = member(params, "toolCall");
    const json* options = member(params, "options");
    Permission permission;
    if (tool)
    {
        permission.toolId = text(*tool, "toolCallId");
    }
    if (options && options->is_array())
    {
        for (const json& option : *options)
        {
            PermissionChoice choice;
            choice.id = text(option, "optionId");
            choice.name = text(option, "name");
            choice.kind = text(option, "kind");
            if (!choice.id.empty())
            {
                permission.choices.push_back(std::move(choice));
            }
        }
    }
    // Nothing to ask the user: no turn runs, it was cancelled, or the question is not whole.
    if (m_state != State::Working || m_cancelling || (!session.empty() && session != m_sessionId) ||
        permission.toolId.empty() || permission.choices.empty())
    {
        respond(id, cancelledOutcome());
        return;
    }
    // What the agent asks about comes with the question: the tool, and often its diff.
    applyTool(*tool);
    permission.key = ++m_nextPermission;
    WaitingPermission waiting;
    waiting.key = permission.key;
    waiting.requestId = id;
    m_waitingPermissions.push_back(std::move(waiting));
    m_permissions.push_back(std::move(permission));
    ++m_revision;
}

void AgentClient::handleResult(const Pending& pending, const json& result)
{
    switch (pending.call)
    {
    case Call::Initialize:
    {
        const json* version = member(result, "protocolVersion");
        if (!version || !version->is_number_integer() || version->get<int>() != kProtocolVersion)
        {
            fail("The agent speaks version " + (version ? dumped(*version) : std::string("?")) +
                 " of the Agent Client Protocol, and this editor speaks version " + std::to_string(kProtocolVersion) + ".");
            return;
        }
        if (const json* info = member(result, "agentInfo"))
        {
            m_agentName = text(*info, "title");
            if (m_agentName.empty())
            {
                m_agentName = text(*info, "name");
            }
            m_agentVersion = text(*info, "version");
        }
        // What it takes in a prompt beside text and links, which every agent takes.
        m_takesImages = false;
        m_keepsSessions = false;
        if (const json* capabilities = member(result, "agentCapabilities"))
        {
            if (const json* inPrompt = member(*capabilities, "promptCapabilities"))
            {
                const json* image = member(*inPrompt, "image");
                m_takesImages = image && image->is_boolean() && image->get<bool>();
            }
            const json* load = member(*capabilities, "loadSession");
            m_keepsSessions = load && load->is_boolean() && load->get<bool>();
        }
        m_signInMethods.clear();
        if (const json* methods = member(result, "authMethods"); methods && methods->is_array())
        {
            for (const json& entry : *methods)
            {
                SignInMethod method;
                method.id = text(entry, "id");
                method.name = text(entry, "name");
                method.description = text(entry, "description");
                method.type = text(entry, "type");
                if (method.type.empty())
                {
                    method.type = "agent";
                }
                if (!method.id.empty())
                {
                    m_signInMethods.push_back(std::move(method));
                }
            }
        }
        ++m_revision;
        openSession();
        return;
    }
    case Call::LoadSession:
        // The conversation was told again before this answer: the session is open.
        m_loading = false;
        m_toldOpens = false;
        m_resumed = true;
        if (const json* options = member(result, "configOptions"))
        {
            setOptions(*options);
        }
        else if (const json* modes = member(result, "modes"))
        {
            setModes(*modes);
        }
        // What the telling left unfinished is as it was left: nothing of it runs now.
        closeTurn();
        ++m_revision;
        setState(State::Ready);
        return;
    case Call::NewSession:
    {
        m_sessionId = text(result, "sessionId");
        if (m_sessionId.empty())
        {
            fail("The agent opened no session.");
            return;
        }
        if (const json* options = member(result, "configOptions"))
        {
            setOptions(*options);
        }
        else if (const json* modes = member(result, "modes"))
        {
            setModes(*modes);
        }
        setState(State::Ready);
        return;
    }
    case Call::Authenticate:
        if (m_sessionId.empty())
        {
            openSession();
        }
        else
        {
            setState(State::Ready);
        }
        return;
    case Call::Prompt:
        m_stopReason = text(result, "stopReason");
        m_cancelling = false;
        // The turn is over: what the agent still asked is void.
        voidPermissions();
        if (m_stopReason == "max_tokens")
        {
            addNotice("warning", "The agent stopped", "It reached the most tokens a turn may take.");
        }
        else if (m_stopReason == "max_turn_requests")
        {
            addNotice("warning", "The agent stopped", "It reached the most steps a turn may take.");
        }
        else if (m_stopReason == "refusal")
        {
            addNotice("warning", "The agent refused to go on", "");
        }
        ++m_revision;
        setState(State::Ready);
        return;
    case Call::SetOption:
        if (const json* options = member(result, "configOptions"))
        {
            setOptions(*options);
        }
        return;
    case Call::SetMode:
        if (Option* option = findOption("mode"))
        {
            option->value = pending.detail;
            ++m_revision;
        }
        return;
    }
}

void AgentClient::handleError(const Pending& pending, const json& error)
{
    const std::string why = errorText(error);
    const bool wantsSignIn = errorCode(error) == kAuthenticationRequired;
    switch (pending.call)
    {
    case Call::Initialize:
        fail("The agent did not take the editor's greeting: " + why);
        return;
    case Call::LoadSession:
        m_loading = false;
        m_toldOpens = false;
        m_sessionId.clear();
        // What it told of the conversation before it gave up is not the conversation.
        m_items.clear();
        m_permissions.clear();
        m_waitingPermissions.clear();
        if (wantsSignIn && !m_signInMethods.empty())
        {
            // Asked for again once the user has signed in.
            m_resumeTried = false;
            setState(State::SignIn);
            return;
        }
        addNotice("warning", "A new conversation", "The agent did not bring the earlier one back: " + why);
        openSession();
        return;
    case Call::NewSession:
        if (!wantsSignIn)
        {
            fail("The agent opened no session: " + why);
            return;
        }
        if (m_signInMethods.empty())
        {
            fail("The agent wants a sign-in and offers no way to do it from here. "
                 "Sign in with the agent's own program, then start it again.");
            return;
        }
        setState(State::SignIn);
        return;
    case Call::Authenticate:
        m_error = "The sign-in did not go through: " + why;
        ++m_revision;
        setState(State::SignIn);
        return;
    case Call::Prompt:
        m_cancelling = false;
        closeTurn();
        if (wantsSignIn && !m_signInMethods.empty())
        {
            addNotice("warning", "The agent wants a sign-in", "Sign in and send the message again.");
            setState(State::SignIn);
            return;
        }
        // How the turn ended, for who decides what goes next (stopReason).
        m_stopReason = "error";
        addNotice("error", "The agent could not answer", why);
        setState(State::Ready);
        return;
    case Call::SetOption:
    case Call::SetMode:
        addNotice("warning", "The agent did not change the option", why);
        return;
    }
}

void AgentClient::handleUpdate(const json& update)
{
    const std::string kind = text(update, "sessionUpdate");
    if (kind == "agent_message_chunk")
    {
        appendText(Item::Kind::Agent, update);
    }
    else if (kind == "agent_thought_chunk")
    {
        appendText(Item::Kind::Thought, update);
    }
    else if (kind == "user_message_chunk" && m_loading)
    {
        // The user's words of an earlier run, told again with the rest of the conversation.
        // In a turn of this run they are the words this client sent, and it has them.
        appendToldUser(update);
    }
    else if (kind == "tool_call" || kind == "tool_call_update")
    {
        applyTool(update);
    }
    else if (kind == "plan")
    {
        std::vector<PlanEntry> entries;
        if (const json* list = member(update, "entries"); list && list->is_array())
        {
            for (const json& entry : *list)
            {
                PlanEntry step;
                step.text = text(entry, "content");
                step.priority = text(entry, "priority");
                step.status = text(entry, "status");
                entries.push_back(std::move(step));
            }
        }
        // One plan a turn: the agent sends the whole list again each time a step changes.
        Item* plan = nullptr;
        for (auto item = m_items.rbegin(); item != m_items.rend() && item->kind != Item::Kind::User; ++item)
        {
            if (item->kind == Item::Kind::Plan)
            {
                plan = &*item;
                break;
            }
        }
        if (!plan)
        {
            m_items.emplace_back();
            plan = &m_items.back();
            plan->kind = Item::Kind::Plan;
        }
        plan->plan = std::move(entries);
        ++m_revision;
    }
    else if (kind == "available_commands_update")
    {
        m_commands.clear();
        if (const json* list = member(update, "availableCommands"); list && list->is_array())
        {
            for (const json& entry : *list)
            {
                Command command;
                command.name = text(entry, "name");
                command.description = text(entry, "description");
                if (const json* input = member(entry, "input"))
                {
                    command.hint = text(*input, "hint");
                }
                if (!command.name.empty())
                {
                    m_commands.push_back(std::move(command));
                }
            }
        }
        ++m_revision;
    }
    else if (kind == "current_mode_update")
    {
        Option* option = m_modesAsOption ? findOption("mode") : nullptr;
        const std::string mode = text(update, "currentModeId");
        if (option && !mode.empty())
        {
            option->value = mode;
            ++m_revision;
        }
    }
    else if (kind == "config_option_update")
    {
        if (const json* options = member(update, "configOptions"))
        {
            setOptions(*options);
        }
    }
    else if (kind == "usage_update")
    {
        const json* used = member(update, "used");
        const json* size = member(update, "size");
        if (used && used->is_number())
        {
            m_usedTokens = used->get<long long>();
        }
        if (size && size->is_number())
        {
            m_contextTokens = size->get<long long>();
        }
        ++m_revision;
    }
    else if (kind == "notice")
    {
        std::string severity = text(update, "severity");
        if (severity != "warning" && severity != "error")
        {
            severity = "info";
        }
        addNotice(severity.c_str(), text(update, "title"), text(update, "description"));
    }
    // The user's own words come back only when a kept session is read again, which this
    // client does not ask for; and a kind it does not know is left alone.
}

void AgentClient::openSession()
{
    json servers = json::array();
    for (const McpServer& server : m_settings.mcpServers)
    {
        json variables = json::array();
        for (const auto& [name, value] : server.environment)
        {
            json variable = json::object();
            variable["name"] = name;
            variable["value"] = value;
            variables.push_back(std::move(variable));
        }
        json entry = json::object();
        entry["name"] = server.name;
        entry["command"] = server.command;
        entry["args"] = server.arguments;
        entry["env"] = std::move(variables);
        servers.push_back(std::move(entry));
    }
    json params = json::object();
    params["cwd"] = m_settings.project.u8string();
    params["mcpServers"] = std::move(servers);
    // The session to go on with, asked for once: the agent tells its conversation again
    // and then answers. Without it, or after it, a new session.
    if (!m_settings.resumeSession.empty() && !m_resumeTried)
    {
        m_resumeTried = true;
        if (m_keepsSessions)
        {
            params["sessionId"] = m_settings.resumeSession;
            m_sessionId = m_settings.resumeSession;
            m_loading = true;
            request("session/load", std::move(params), Call::LoadSession);
            setState(State::Starting);
            return;
        }
        addNotice("warning", "A new conversation", "This agent does not bring an earlier conversation back.");
    }
    request("session/new", std::move(params), Call::NewSession);
    setState(State::Starting);
}

void AgentClient::setState(State state)
{
    if (m_state != state)
    {
        m_state = state;
        ++m_revision;
    }
}

void AgentClient::fail(const std::string& why)
{
    if (m_process.started())
    {
        int code = 0;
        endProgram(code);
    }
    m_error = why;
    m_pending.clear();
    closeTurn();
    ++m_revision;
    setState(State::Failed);
}

bool AgentClient::endProgram(int& exitCode)
{
    // The code only when the program ended by itself: after kill it is this side's doing.
    const bool byItself = m_process.exited(exitCode);
    m_process.kill();
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        m_quitWriter = true;
    }
    m_outboxSignal.notify_all();
    for (std::thread* thread : {&m_reader, &m_errorReader, &m_writer})
    {
        if (thread->joinable())
        {
            thread->join();
        }
    }
    std::vector<std::string> lines;
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        lines.swap(m_logInbox);
        m_inbox.clear();
        m_outbox.clear();
    }
    takeLog(lines);
    m_process.close();
    return byItself;
}

void AgentClient::takeLog(std::vector<std::string>& lines)
{
    for (std::string& line : lines)
    {
        m_log.push_back(std::move(line));
        ++m_revision;
    }
    while (m_log.size() > kLogLines)
    {
        m_log.pop_front();
    }
    lines.clear();
}

void AgentClient::voidPermissions()
{
    // The agent is owed an answer to each permission it waits for. (Nothing is sent to a
    // program that has ended.)
    for (const WaitingPermission& waiting : m_waitingPermissions)
    {
        respond(waiting.requestId, cancelledOutcome());
    }
    if (!m_permissions.empty())
    {
        ++m_revision;
    }
    m_permissions.clear();
    m_waitingPermissions.clear();
}

void AgentClient::closeTurn()
{
    voidPermissions();
    // What the agent was doing will not be told as done.
    for (Item& item : m_items)
    {
        if (item.kind == Item::Kind::Tool && (item.status == "pending" || item.status == "in_progress"))
        {
            item.status = "cancelled";
            ++m_revision;
        }
    }
}

void AgentClient::appendText(Item::Kind kind, const json& update)
{
    const json* content = member(update, "content");
    if (!content)
    {
        return;
    }
    const std::string piece = blockText(*content);
    if (piece.empty())
    {
        return;
    }
    // Pieces of one message follow one another; another id, or anything in between, begins
    // a new one.
    const std::string id = text(update, "messageId");
    const bool goesOn = !m_items.empty() && m_items.back().kind == kind &&
                        (id.empty() || m_items.back().id.empty() || m_items.back().id == id);
    if (!goesOn)
    {
        m_items.emplace_back();
        m_items.back().kind = kind;
    }
    Item& item = m_items.back();
    if (item.id.empty())
    {
        item.id = id;
    }
    item.text += piece;
    ++m_revision;
}

// A piece of a message of the user's that the agent tells again. A message was sent as a
// note (left out here), the words, and a link or a picture for each file. The words open a
// message, and what is no words goes with the message before it; when the agent names the
// messages, a piece goes with the message of its name.
void AgentClient::appendToldUser(const json& update)
{
    const json* content = member(update, "content");
    if (!content)
    {
        return;
    }
    std::string piece = blockText(*content);
    const bool words = text(*content, "type") == "text";
    const std::size_t opening = std::strlen(kNoteOpening);
    if (words && piece.compare(0, opening, kNoteOpening) == 0)
    {
        // The note is a line. An agent may tell it in one piece with the words after it.
        const std::size_t line = piece.find('\n');
        const std::size_t rest = line == std::string::npos ? std::string::npos : piece.find_first_not_of("\r\n", line);
        piece = rest == std::string::npos ? std::string() : piece.substr(rest);
        m_toldOpens = true;
    }
    if (piece.empty())
    {
        return;
    }
    const std::string id = text(update, "messageId");
    const bool after = !m_items.empty() && m_items.back().kind == Item::Kind::User;
    bool goesOn = false;
    if (after && !id.empty() && !m_items.back().id.empty())
    {
        goesOn = m_items.back().id == id;
    }
    else
    {
        goesOn = after && !words && !m_toldOpens;
    }
    m_toldOpens = false;
    if (!goesOn)
    {
        m_items.emplace_back();
        m_items.back().kind = Item::Kind::User;
        m_items.back().id = id;
    }
    Item& item = m_items.back();
    // Words told in pieces are one text; a link or a picture has a line of its own.
    if (goesOn && !words && !item.text.empty())
    {
        item.text += "\n";
    }
    item.text += piece;
    ++m_revision;
}

void AgentClient::applyTool(const json& tool)
{
    const std::string id = text(tool, "toolCallId");
    if (id.empty())
    {
        return;
    }
    Item* item = nullptr;
    for (auto known = m_items.rbegin(); known != m_items.rend(); ++known)
    {
        if (known->kind == Item::Kind::Tool && known->id == id)
        {
            item = &*known;
            break;
        }
    }
    if (!item)
    {
        m_items.emplace_back();
        item = &m_items.back();
        item->kind = Item::Kind::Tool;
        item->id = id;
        item->toolKind = "other";
        item->status = "pending";
    }
    // Only what the agent names changes; a list it names takes the place of the one before.
    if (const std::string title = text(tool, "title"); !title.empty())
    {
        item->title = title;
    }
    if (const std::string kind = text(tool, "kind"); !kind.empty())
    {
        item->toolKind = kind;
    }
    if (const std::string status = text(tool, "status"); !status.empty())
    {
        item->status = status;
    }
    if (const json* content = member(tool, "content"); content && content->is_array())
    {
        item->parts.clear();
        for (const json& entry : *content)
        {
            const std::string type = text(entry, "type");
            ToolPart part;
            if (type == "content")
            {
                if (const json* block = member(entry, "content"))
                {
                    part.text = blockText(*block);
                }
                if (part.text.empty())
                {
                    continue;
                }
            }
            else if (type == "diff")
            {
                part.kind = ToolPart::Kind::Diff;
                part.path = text(entry, "path");
                part.text = text(entry, "newText");
                part.created = member(entry, "oldText") == nullptr;
                part.oldText = text(entry, "oldText");
            }
            else if (type == "terminal")
            {
                part.text = "[terminal]";
            }
            else
            {
                continue;
            }
            item->parts.push_back(std::move(part));
        }
    }
    if (const json* locations = member(tool, "locations"); locations && locations->is_array())
    {
        item->locations.clear();
        for (const json& entry : *locations)
        {
            Location location;
            location.path = text(entry, "path");
            const json* line = member(entry, "line");
            if (line && line->is_number_integer())
            {
                location.line = std::max(line->get<int>(), 0);
            }
            if (!location.path.empty())
            {
                item->locations.push_back(std::move(location));
            }
        }
    }
    if (const json* input = member(tool, "rawInput"))
    {
        item->input = dumped(*input);
        if (item->input.size() > kToolInputLength)
        {
            item->input.resize(kToolInputLength);
        }
    }
    ++m_revision;
}

void AgentClient::setOptions(const json& options)
{
    m_options.clear();
    m_modesAsOption = false;
    const auto addChoice = [](Option& option, const json& entry, const std::string& group) {
        Choice choice;
        choice.value = text(entry, "value");
        if (choice.value.empty())
        {
            return;
        }
        choice.name = text(entry, "name");
        if (choice.name.empty())
        {
            choice.name = choice.value;
        }
        choice.description = text(entry, "description");
        choice.group = group;
        option.choices.push_back(std::move(choice));
    };
    if (options.is_array())
    {
        for (const json& entry : options)
        {
            Option option;
            option.id = text(entry, "id");
            option.name = text(entry, "name");
            option.description = text(entry, "description");
            option.category = text(entry, "category");
            const std::string type = text(entry, "type");
            const json* current = member(entry, "currentValue");
            if (option.id.empty())
            {
                continue;
            }
            if (type == "boolean")
            {
                option.toggle = true;
                option.on = current && current->is_boolean() && current->get<bool>();
            }
            else if (type == "select")
            {
                option.value = (current && current->is_string()) ? current->get<std::string>() : std::string();
                if (const json* choices = member(entry, "options"); choices && choices->is_array())
                {
                    // Either the choices, or groups of them.
                    for (const json& choice : *choices)
                    {
                        const json* grouped = member(choice, "options");
                        if (grouped && grouped->is_array())
                        {
                            const std::string group = text(choice, "name");
                            for (const json& inner : *grouped)
                            {
                                addChoice(option, inner, group);
                            }
                        }
                        else
                        {
                            addChoice(option, choice, std::string());
                        }
                    }
                }
            }
            else
            {
                // A kind of option this client does not know: the agent keeps its value.
                continue;
            }
            m_options.push_back(std::move(option));
        }
    }
    ++m_revision;
}

void AgentClient::setModes(const json& modes)
{
    m_options.clear();
    m_modesAsOption = false;
    Option option;
    option.id = "mode";
    option.name = "Mode";
    option.category = "mode";
    option.value = text(modes, "currentModeId");
    if (const json* list = member(modes, "availableModes"); list && list->is_array())
    {
        for (const json& entry : *list)
        {
            Choice choice;
            choice.value = text(entry, "id");
            choice.name = text(entry, "name");
            choice.description = text(entry, "description");
            if (choice.name.empty())
            {
                choice.name = choice.value;
            }
            if (!choice.value.empty())
            {
                option.choices.push_back(std::move(choice));
            }
        }
    }
    if (!option.choices.empty())
    {
        m_options.push_back(std::move(option));
        m_modesAsOption = true;
    }
    ++m_revision;
}

void AgentClient::addNotice(const char* status, const std::string& title, const std::string& words)
{
    m_items.emplace_back();
    Item& item = m_items.back();
    item.kind = Item::Kind::Notice;
    item.status = status;
    item.title = title;
    item.text = words;
    ++m_revision;
}

AgentClient::Option* AgentClient::findOption(const std::string& id)
{
    for (Option& option : m_options)
    {
        if (option.id == id)
        {
            return &option;
        }
    }
    return nullptr;
}

void AgentClient::readLoop()
{
    LineSplitter splitter;
    std::vector<char> chunk(1u << 16);
    std::vector<json> messages;
    std::vector<std::string> strays;
    const auto takeLine = [&](const char* begin, std::size_t length) {
        trimLine(begin, length);
        if (length == 0)
        {
            return;
        }
        json message = json::parse(begin, begin + length, nullptr, false);
        if (message.is_object())
        {
            messages.push_back(std::move(message));
        }
        else
        {
            // Not a message: kept for whoever looks into why the agent does not answer.
            strays.emplace_back(begin, std::min(length, kLogLineLength));
        }
    };
    const auto handOver = [&]() {
        if (messages.empty() && strays.empty())
        {
            return;
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        for (json& message : messages)
        {
            m_inbox.push_back(std::move(message));
        }
        for (std::string& stray : strays)
        {
            if (m_logInbox.size() < kLogWaiting)
            {
                m_logInbox.push_back(std::move(stray));
            }
        }
        messages.clear();
        strays.clear();
    };
    bool tooLong = false;
    for (;;)
    {
        const int got = m_process.readOutput(chunk.data(), static_cast<int>(chunk.size()));
        if (got <= 0)
        {
            break;
        }
        splitter.add(chunk.data(), static_cast<std::size_t>(got), takeLine);
        handOver();
        if (splitter.waiting() > kLongestLine)
        {
            tooLong = true;
            break;
        }
    }
    if (!tooLong)
    {
        splitter.finish(takeLine);
        handOver();
    }
    std::lock_guard<std::mutex> lock(m_mutex);
    m_outputTooLong = tooLong;
    m_outputEnded = true;
}

void AgentClient::errorLoop()
{
    LineSplitter splitter;
    std::vector<char> chunk(1u << 12);
    std::vector<std::string> lines;
    const auto takeLine = [&](const char* begin, std::size_t length) {
        trimLine(begin, length);
        if (length > 0)
        {
            lines.emplace_back(begin, std::min(length, kLogLineLength));
        }
    };
    const auto handOver = [&]() {
        if (lines.empty())
        {
            return;
        }
        std::lock_guard<std::mutex> lock(m_mutex);
        for (std::string& line : lines)
        {
            // A program that writes faster than the editor reads loses lines, not memory.
            if (m_logInbox.size() < kLogWaiting)
            {
                m_logInbox.push_back(std::move(line));
            }
        }
        lines.clear();
    };
    for (;;)
    {
        const int got = m_process.readError(chunk.data(), static_cast<int>(chunk.size()));
        if (got <= 0)
        {
            break;
        }
        splitter.add(chunk.data(), static_cast<std::size_t>(got), takeLine);
        // Text with no line end, as a progress bar writes it, is shown in pieces.
        if (splitter.waiting() > kLogLineLength)
        {
            splitter.finish(takeLine);
        }
        handOver();
    }
    splitter.finish(takeLine);
    handOver();
}

void AgentClient::writeLoop()
{
    for (;;)
    {
        std::string line;
        bool closeInput = false;
        {
            std::unique_lock<std::mutex> lock(m_mutex);
            m_outboxSignal.wait(lock, [this]() {
                return m_quitWriter || !m_outbox.empty() || (m_closeInput && !m_inputClosed);
            });
            if (m_quitWriter)
            {
                return;
            }
            if (!m_outbox.empty())
            {
                line = std::move(m_outbox.front());
                m_outbox.pop_front();
            }
            else
            {
                // Everything was sent: the input may end now.
                closeInput = true;
                m_inputClosed = true;
            }
        }
        if (closeInput)
        {
            m_process.closeInput();
            continue;
        }
        if (!m_process.write(line.data(), line.size()))
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_writeFailed = true;
            m_outbox.clear();
        }
    }
}
