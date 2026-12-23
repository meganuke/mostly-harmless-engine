#include "Render/OpenGL/OpenGLCompute.h"

#include "MostlyHarmless/Log.h"
#include "MostlyHarmless/Paths.h"
#include "Platform.h"

#include <algorithm>
#include <cstring>

namespace mh
{

namespace
{

// The uniform binding point of a program's parameters. 0 to 3 belong to the renderer's own
// blocks (OpenGLProgram.cpp).
constexpr GLuint kParamBinding = 8;

void replaceAll(std::string& text, const std::string& from, const std::string& to)
{
    for (std::size_t at = text.find(from); at != std::string::npos; at = text.find(from, at + to.size()))
    {
        text.replace(at, from.size(), to);
    }
}

// The Vulkan GLSL of a compute program, as OpenGL takes it: its own version line, no
// descriptor sets, no include extension, and the includes pasted in (they live one folder
// up, where the Vulkan build looks for them).
bool openGlSource(const std::filesystem::path& file, std::string& source)
{
    if (!readTextFile(file, source))
    {
        return false;
    }
    const std::string needle = "#include \"";
    for (std::size_t at = source.find(needle); at != std::string::npos; at = source.find(needle))
    {
        const std::size_t nameStart = at + needle.size();
        const std::size_t nameEnd = source.find('"', nameStart);
        if (nameEnd == std::string::npos)
        {
            return false;
        }
        const std::string name = source.substr(nameStart, nameEnd - nameStart);
        std::string included;
        if (!readTextFile(file.parent_path().parent_path() / name, included) &&
            !readTextFile(file.parent_path() / name, included))
        {
            logError("Compute include missing: %s", name.c_str());
            return false;
        }
        source.replace(at, nameEnd + 1 - at, included + "\n");
    }
    replaceAll(source, "#version 450", "#version 430 core");
    replaceAll(source, "#extension GL_GOOGLE_include_directive : require", "");
    replaceAll(source, "set = 0, ", "");
    return true;
}

} // namespace

bool OpenGLCompute::create()
{
    if (!GLAD_GL_VERSION_4_3)
    {
        return false;
    }
    glGenBuffers(1, &m_params);
    glBindBuffer(GL_UNIFORM_BUFFER, m_params);
    glBufferData(GL_UNIFORM_BUFFER, ComputeDispatch::kMaxParamBytes, nullptr, GL_DYNAMIC_DRAW);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    m_ready = m_params != 0;
    return m_ready;
}

void OpenGLCompute::destroy()
{
    for (auto& entry : m_buffers)
    {
        glDeleteBuffers(1, &entry.second.name);
    }
    m_buffers.clear();
    for (Program& program : m_programs)
    {
        if (program.program)
        {
            glDeleteProgram(program.program);
        }
    }
    m_programs.clear();
    for (Pending& pending : m_pending)
    {
        glDeleteSync(pending.fence);
        glDeleteBuffers(1, &pending.staging);
    }
    m_pending.clear();
    if (m_params)
    {
        glDeleteBuffers(1, &m_params);
        m_params = 0;
    }
    m_queue.clear();
    m_lateQueue.clear();
    m_late = false;
    m_arrived.clear();
    m_ready = false;
}

const OpenGLCompute::Buffer* OpenGLCompute::find(std::uint32_t id) const
{
    const auto found = m_buffers.find(id);
    return found != m_buffers.end() ? &found->second : nullptr;
}

GLuint OpenGLCompute::buffer(std::uint32_t id) const
{
    const Buffer* found = find(id);
    return found ? found->name : 0;
}

std::uint32_t OpenGLCompute::createBuffer(std::size_t bytes)
{
    if (!m_ready || bytes == 0)
    {
        return 0;
    }
    bytes = (bytes + 3) & ~static_cast<std::size_t>(3);
    Buffer made;
    made.bytes = bytes;
    glGenBuffers(1, &made.name);
    if (!made.name)
    {
        return 0;
    }
    const std::vector<std::uint8_t> zeros(bytes, 0);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, made.name);
    glBufferData(GL_SHADER_STORAGE_BUFFER, static_cast<GLsizeiptr>(bytes), zeros.data(), GL_DYNAMIC_COPY);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    const std::uint32_t id = m_nextBuffer++;
    m_buffers.emplace(id, made);
    return id;
}

void OpenGLCompute::destroyBuffer(std::uint32_t buffer)
{
    const auto found = m_buffers.find(buffer);
    if (found == m_buffers.end())
    {
        return;
    }
    // The driver keeps the memory for as long as a draw it already took still needs it.
    glDeleteBuffers(1, &found->second.name);
    m_buffers.erase(found);
}

std::size_t OpenGLCompute::bufferBytes(std::uint32_t buffer) const
{
    const Buffer* found = find(buffer);
    return found ? found->bytes : 0;
}

void OpenGLCompute::writeBuffer(std::uint32_t buffer, std::size_t offset, const void* data, std::size_t bytes)
{
    const Buffer* found = find(buffer);
    if (!found || !data || bytes == 0 || offset + bytes > found->bytes)
    {
        return;
    }
    Operation write;
    write.kind = Operation::Kind::Write;
    write.buffer = buffer;
    write.offset = offset;
    write.bytes = bytes;
    write.data.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + bytes);
    queue().push_back(std::move(write));
}

std::uint32_t OpenGLCompute::program(const char* name)
{
    if (!m_ready || !name || !name[0])
    {
        return 0;
    }
    for (std::size_t i = 0; i < m_programs.size(); ++i)
    {
        if (m_programs[i].name == name)
        {
            return m_programs[i].program ? static_cast<std::uint32_t>(i + 1) : 0;
        }
    }
    Program made;
    made.name = name;
    const auto file = executableDir() / "shaders" / "vulkan" / (std::string(name) + ".comp");
    std::string source;
    if (!openGlSource(file, source))
    {
        logError("Compute program missing: %s", pathToUtf8(file).c_str());
    }
    else
    {
        const GLuint shader = glCreateShader(GL_COMPUTE_SHADER);
        const char* text = source.c_str();
        glShaderSource(shader, 1, &text, nullptr);
        glCompileShader(shader);
        GLint ok = 0;
        glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
        if (ok)
        {
            made.program = glCreateProgram();
            glAttachShader(made.program, shader);
            glLinkProgram(made.program);
            glGetProgramiv(made.program, GL_LINK_STATUS, &ok);
        }
        if (!ok)
        {
            char info[1024] = {};
            if (made.program)
            {
                glGetProgramInfoLog(made.program, sizeof(info) - 1, nullptr, info);
                glDeleteProgram(made.program);
                made.program = 0;
            }
            else
            {
                glGetShaderInfoLog(shader, sizeof(info) - 1, nullptr, info);
            }
            logError("Compute program %s does not build: %s", name, info);
        }
        else
        {
            // The parameter block is the program's only uniform block, whatever its name.
            GLint blocks = 0;
            glGetProgramiv(made.program, GL_ACTIVE_UNIFORM_BLOCKS, &blocks);
            for (GLint block = 0; block < blocks; ++block)
            {
                glUniformBlockBinding(made.program, static_cast<GLuint>(block), kParamBinding);
            }
        }
        glDeleteShader(shader);
    }
    m_programs.push_back(made);
    return made.program ? static_cast<std::uint32_t>(m_programs.size()) : 0;
}

void OpenGLCompute::dispatch(const ComputeDispatch& dispatch)
{
    if (dispatch.program == 0 || dispatch.program > m_programs.size() || dispatch.groupsX == 0 ||
        dispatch.groupsY == 0 || dispatch.groupsZ == 0)
    {
        return;
    }
    Operation run;
    run.kind = Operation::Kind::Dispatch;
    run.dispatch = dispatch;
    const std::uint32_t bytes = std::min(dispatch.paramBytes, ComputeDispatch::kMaxParamBytes);
    if (dispatch.params && bytes > 0)
    {
        run.data.assign(
            static_cast<const std::uint8_t*>(dispatch.params), static_cast<const std::uint8_t*>(dispatch.params) + bytes);
    }
    run.dispatch.params = nullptr;
    queue().push_back(std::move(run));
}

std::uint32_t OpenGLCompute::requestReadback(std::uint32_t buffer, std::size_t offset, std::size_t bytes)
{
    const Buffer* found = find(buffer);
    if (!found || bytes == 0 || offset + bytes > found->bytes)
    {
        return 0;
    }
    Operation read;
    read.kind = Operation::Kind::Readback;
    read.buffer = buffer;
    read.offset = offset;
    read.bytes = bytes;
    read.ticket = m_nextTicket++;
    const std::uint32_t ticket = read.ticket;
    queue().push_back(std::move(read));
    return ticket;
}

bool OpenGLCompute::takeReadback(std::uint32_t ticket, void* out, std::size_t bytes)
{
    const auto found = m_arrived.find(ticket);
    if (found == m_arrived.end())
    {
        return false;
    }
    if (out && bytes > 0)
    {
        std::memcpy(out, found->second.data(), std::min(bytes, found->second.size()));
    }
    m_arrived.erase(found);
    return true;
}

void OpenGLCompute::poll()
{
    for (std::size_t i = 0; i < m_pending.size();)
    {
        Pending& pending = m_pending[i];
        const GLenum state = glClientWaitSync(pending.fence, 0, 0);
        if (state != GL_ALREADY_SIGNALED && state != GL_CONDITION_SATISFIED)
        {
            ++i;
            continue;
        }
        std::vector<std::uint8_t> bytes(pending.bytes);
        glBindBuffer(GL_COPY_READ_BUFFER, pending.staging);
        glGetBufferSubData(GL_COPY_READ_BUFFER, 0, static_cast<GLsizeiptr>(pending.bytes), bytes.data());
        glBindBuffer(GL_COPY_READ_BUFFER, 0);
        m_arrived[pending.ticket] = std::move(bytes);
        glDeleteSync(pending.fence);
        glDeleteBuffers(1, &pending.staging);
        m_pending.erase(m_pending.begin() + static_cast<std::ptrdiff_t>(i));
    }
}

void OpenGLCompute::execute()
{
    run(m_queue);
}

void OpenGLCompute::executeAfterScene()
{
    run(m_lateQueue);
}

void OpenGLCompute::run(std::vector<Operation>& queue)
{
    if (!m_ready || queue.empty())
    {
        queue.clear();
        return;
    }
    for (Operation& operation : queue)
    {
        const Buffer* target = operation.kind == Operation::Kind::Dispatch ? nullptr : find(operation.buffer);
        switch (operation.kind)
        {
        case Operation::Kind::Write:
            if (target)
            {
                glBindBuffer(GL_SHADER_STORAGE_BUFFER, target->name);
                glBufferSubData(
                    GL_SHADER_STORAGE_BUFFER,
                    static_cast<GLintptr>(operation.offset),
                    static_cast<GLsizeiptr>(operation.bytes),
                    operation.data.data());
            }
            break;
        case Operation::Kind::Readback:
            if (target)
            {
                Pending pending;
                pending.bytes = operation.bytes;
                pending.ticket = operation.ticket;
                glGenBuffers(1, &pending.staging);
                glBindBuffer(GL_COPY_WRITE_BUFFER, pending.staging);
                glBufferData(GL_COPY_WRITE_BUFFER, static_cast<GLsizeiptr>(operation.bytes), nullptr, GL_STREAM_READ);
                glBindBuffer(GL_COPY_READ_BUFFER, target->name);
                glCopyBufferSubData(
                    GL_COPY_READ_BUFFER,
                    GL_COPY_WRITE_BUFFER,
                    static_cast<GLintptr>(operation.offset),
                    0,
                    static_cast<GLsizeiptr>(operation.bytes));
                glBindBuffer(GL_COPY_READ_BUFFER, 0);
                glBindBuffer(GL_COPY_WRITE_BUFFER, 0);
                pending.fence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
                m_pending.push_back(pending);
            }
            break;
        case Operation::Kind::Dispatch:
        {
            const ComputeDispatch& run = operation.dispatch;
            const Program& program = m_programs[run.program - 1];
            if (!program.program)
            {
                break;
            }
            std::uint8_t params[ComputeDispatch::kMaxParamBytes] = {};
            if (!operation.data.empty())
            {
                std::memcpy(params, operation.data.data(), operation.data.size());
            }
            glBindBuffer(GL_UNIFORM_BUFFER, m_params);
            glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(params), params);
            glBindBufferBase(GL_UNIFORM_BUFFER, kParamBinding, m_params);
            for (std::uint32_t i = 0; i < ComputeDispatch::kMaxBuffers; ++i)
            {
                const Buffer* bound = run.buffers[i] != 0 ? find(run.buffers[i]) : nullptr;
                glBindBufferBase(GL_SHADER_STORAGE_BUFFER, i + 1, bound ? bound->name : 0);
            }
            glUseProgram(program.program);
            glDispatchCompute(run.groupsX, run.groupsY, run.groupsZ);
            break;
        }
        }
        // What this wrote is seen by the next operation and by the draws.
        glMemoryBarrier(GL_ALL_BARRIER_BITS);
    }
    glUseProgram(0);
    glBindBuffer(GL_SHADER_STORAGE_BUFFER, 0);
    glBindBuffer(GL_UNIFORM_BUFFER, 0);
    queue.clear();
}

} // namespace mh
