#include "Render/OpenGL/OpenGLProgram.h"

#include "MostlyHarmless/Log.h"
#include "Platform.h"

#include <algorithm>
#include <string>

namespace mh
{
namespace
{

GLenum toGlShaderType(ProgramType type)
{
    switch (type)
    {
    case ProgramType::Vertex:
        return GL_VERTEX_SHADER;
    case ProgramType::Fragment:
        return GL_FRAGMENT_SHADER;
    }
    return GL_VERTEX_SHADER;
}

// Desktop GL 3.3 has no #include. Paste each quoted include from the shader directory once.
bool spliceShaderIncludes(const std::filesystem::path& shaderPath, std::string& source)
{
    const std::string needle = "#include \"";
    std::string spliced;
    spliced.reserve(source.size());
    std::size_t cursor = 0;
    while (cursor < source.size())
    {
        const std::size_t at = source.find(needle, cursor);
        if (at == std::string::npos)
        {
            spliced.append(source, cursor, std::string::npos);
            break;
        }
        spliced.append(source, cursor, at - cursor);
        const std::size_t nameStart = at + needle.size();
        const std::size_t nameEnd = source.find('"', nameStart);
        if (nameEnd == std::string::npos)
        {
            logError("Shader include is missing its closing quote: %s", shaderPath.string().c_str());
            return false;
        }
        const std::string name = source.substr(nameStart, nameEnd - nameStart);
        std::string included;
        const std::filesystem::path includePath = shaderPath.parent_path() / name;
        if (!readTextFile(includePath, included))
        {
            logError("Shader include missing: %s", includePath.string().c_str());
            return false;
        }
        spliced += included;
        spliced += '\n';
        cursor = nameEnd + 1;
    }
    source.swap(spliced);
    return true;
}

void bindUniformBlocks(GLuint program)
{
    const GLuint skin = glGetUniformBlockIndex(program, "SkinBones");
    if (skin != GL_INVALID_INDEX)
    {
        glUniformBlockBinding(program, skin, 0);
    }
    // Binding 1. The default uniform block cannot hold a second cascade matrix
    // array under the OpenGL 3.3 minimum of 1024 fragment components.
    const GLuint shadows = glGetUniformBlockIndex(program, "ShadowMatrices");
    if (shadows != GL_INVALID_INDEX)
    {
        glUniformBlockBinding(program, shadows, 1);
    }
    // Binding 2: the frame lights (light_block.glsl).
    const GLuint lights = glGetUniformBlockIndex(program, "LightBlock");
    if (lights != GL_INVALID_INDEX)
    {
        glUniformBlockBinding(program, lights, 2);
    }
    // Binding 3: the previous pose of the motion pass (motion.vert).
    const GLuint prevSkin = glGetUniformBlockIndex(program, "SkinBonesPrev");
    if (prevSkin != GL_INVALID_INDEX)
    {
        glUniformBlockBinding(program, prevSkin, 3);
    }
}

} // namespace

OpenGLProgram::OpenGLProgram(std::string name, ProgramType type)
    : Program(std::move(name), type)
{
}

OpenGLProgram::~OpenGLProgram()
{
    unload();
}

bool OpenGLProgram::load()
{
    unload();

    std::string source;
    if (!readTextFile(sourceFile(), source))
    {
        return false;
    }

    if (!spliceShaderIncludes(sourceFile(), source))
    {
        return false;
    }
    if (m_instanced)
    {
        // Every G-buffer vertex shader declares these two, with these words; the shadow
        // shaders call the second uWorld.
        const std::string mvp = "uniform mat4 uMVP;";
        const std::size_t mvpAt = source.find(mvp);
        std::string name = "uModel";
        std::string model = "uniform mat4 uModel;";
        std::size_t modelAt = source.find(model);
        if (modelAt == std::string::npos)
        {
            name = "uWorld";
            model = "uniform mat4 uWorld;";
            modelAt = source.find(model);
        }
        if (mvpAt == std::string::npos || modelAt == std::string::npos)
        {
            logError("%s cannot be drawn instanced: it has no uMVP and uModel", sourceFile().string().c_str());
            return false;
        }
        // The later one first, so the earlier offset still holds.
        const std::string instancedModel =
            "layout(location = " + std::to_string(kInstanceWorldLocation) + ") in mat4 " + name + ";";
        const std::string instancedMvp = "uniform mat4 uInstanceViewProj;\n#define uMVP (uInstanceViewProj * " + name + ")";
        if (modelAt > mvpAt)
        {
            source.replace(modelAt, model.size(), instancedModel);
            source.replace(mvpAt, mvp.size(), instancedMvp);
        }
        else
        {
            source.replace(mvpAt, mvp.size(), instancedMvp);
            source.replace(modelAt, model.size(), instancedModel);
        }
    }

    if (m_batched)
    {
        const std::string mvp = "uniform mat4 uMVP;";
        const std::size_t mvpAt = source.find(mvp);
        std::string name = "uModel";
        std::string model = "uniform mat4 uModel;";
        std::size_t modelAt = source.find(model);
        if (modelAt == std::string::npos)
        {
            name = "uWorld";
            model = "uniform mat4 uWorld;";
            modelAt = source.find(model);
        }
        if (mvpAt == std::string::npos)
        {
            logError("%s cannot be drawn in batches: it has no uMVP", sourceFile().string().c_str());
            return false;
        }
        // The shaders drawn this way declare gl_Position invariant: a batch has to come to the
        // position the single draw would, which other passes test their depth against.
        const std::string records =
            "uniform samplerBuffer uBatchRecords;\n"
            "uniform int uBatchBase;\n"
            "mat4 mhBatchMatrix(int which)\n"
            "{\n"
            "    int at = (uBatchBase + gl_InstanceID) * 8 + which * 4;\n"
            "    return mat4(texelFetch(uBatchRecords, at), texelFetch(uBatchRecords, at + 1),\n"
            "                texelFetch(uBatchRecords, at + 2), texelFetch(uBatchRecords, at + 3));\n"
            "}\n";
        const std::string batchedMvp = "#define uMVP mhBatchMatrix(1)";
        const std::string batchedModel = "#define " + name + " mhBatchMatrix(0)";
        // The later one first, so the earlier offset still holds; the function goes with the
        // earlier one. depth_prepass has no model matrix.
        if (modelAt == std::string::npos)
        {
            source.replace(mvpAt, mvp.size(), records + batchedMvp);
        }
        else if (modelAt > mvpAt)
        {
            source.replace(modelAt, model.size(), batchedModel);
            source.replace(mvpAt, mvp.size(), records + batchedMvp);
        }
        else
        {
            source.replace(mvpAt, mvp.size(), batchedMvp);
            source.replace(modelAt, model.size(), records + batchedModel);
        }
    }

    m_shader = glCreateShader(toGlShaderType(type()));
    const char* src = source.c_str();
    glShaderSource(m_shader, 1, &src, nullptr);
    glCompileShader(m_shader);

    GLint ok = 0;
    glGetShaderiv(m_shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        GLint logLength = 0;
        glGetShaderiv(m_shader, GL_INFO_LOG_LENGTH, &logLength);
        std::string info(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        glGetShaderInfoLog(m_shader, logLength, nullptr, info.data());
        logError("%s compile failed: %s", sourceFile().string().c_str(), info.c_str());
        unload();
        return false;
    }

    setLoaded(true);
    return true;
}

void OpenGLProgram::unload()
{
    if (m_shader)
    {
        glDeleteShader(m_shader);
        m_shader = 0;
    }
    setLoaded(false);
}

Program* OpenGLProgramFactory::create(const std::string& name, ProgramType type)
{
    return new OpenGLProgram(name, type);
}

void OpenGLProgramFactory::destroy(Program* program)
{
    delete program;
}

bool OpenGLLinkedProgram::link(const OpenGLProgram& vertex, const OpenGLProgram& fragment)
{
    destroy();

    if (!vertex.isLoaded() || !fragment.isLoaded())
    {
        logError("Cannot link GL program: shader stages are not loaded");
        return false;
    }

    m_program = glCreateProgram();
    glAttachShader(m_program, vertex.shaderId());
    glAttachShader(m_program, fragment.shaderId());
    glLinkProgram(m_program);

    GLint ok = 0;
    glGetProgramiv(m_program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        GLint logLength = 0;
        glGetProgramiv(m_program, GL_INFO_LOG_LENGTH, &logLength);
        std::string info(static_cast<std::size_t>(std::max(logLength, 1)), '\0');
        glGetProgramInfoLog(m_program, logLength, nullptr, info.data());
        logError("Shader link failed: %s", info.c_str());
        destroy();
        return false;
    }

    bindUniformBlocks(m_program);
    return true;
}

void OpenGLLinkedProgram::destroy()
{
    m_locations.clear();
    if (m_program)
    {
        glDeleteProgram(m_program);
        m_program = 0;
    }
}

void OpenGLLinkedProgram::bind() const
{
    glUseProgram(m_program);
}

GLint OpenGLLinkedProgram::location(const char* name) const
{
    auto it = m_locations.find(name);
    if (it != m_locations.end())
    {
        return it->second;
    }

    const GLint loc = glGetUniformLocation(m_program, name);
    m_locations.emplace(name, loc);
    return loc;
}

void OpenGLLinkedProgram::setUniform(const char* name, const Matrix4& value) const
{
    const GLint loc = location(name);
    if (loc >= 0)
    {
        glUniformMatrix4fv(loc, 1, GL_FALSE, value.m);
    }
}

void OpenGLLinkedProgram::setUniform(const char* name, const Matrix4* values, int count) const
{
    const GLint loc = location(name);
    if (loc >= 0 && values && count > 0)
    {
        glUniformMatrix4fv(loc, count, GL_FALSE, values[0].m);
    }
}

void OpenGLLinkedProgram::setUniform(const char* name, const vector3& value) const
{
    const GLint loc = location(name);
    if (loc >= 0)
    {
        glUniform3f(loc, value.x, value.y, value.z);
    }
}

void OpenGLLinkedProgram::setUniform(const char* name, float value) const
{
    const GLint loc = location(name);
    if (loc >= 0)
    {
        glUniform1f(loc, value);
    }
}

void OpenGLLinkedProgram::setUniform(const char* name, int value) const
{
    const GLint loc = location(name);
    if (loc >= 0)
    {
        glUniform1i(loc, value);
    }
}

void OpenGLLinkedProgram::setUniform2f(const char* name, float x, float y) const
{
    const GLint loc = location(name);
    if (loc >= 0)
    {
        glUniform2f(loc, x, y);
    }
}

void OpenGLLinkedProgram::setUniform4fv(const char* name, const float* values, int count) const
{
    const GLint loc = location(name);
    if (loc >= 0 && count > 0)
    {
        glUniform4fv(loc, count, values);
    }
}

} // namespace mh
