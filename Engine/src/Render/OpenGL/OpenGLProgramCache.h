#pragma once

#include "MostlyHarmless/Program.h"
#include "Render/OpenGL/OpenGLProgram.h"

#include <memory>
#include <string>
#include <unordered_map>

namespace mh
{

class OpenGLProgramCache
{
public:
    explicit OpenGLProgramCache(ProgramFactory& programs);
    ~OpenGLProgramCache();

    OpenGLProgramCache(const OpenGLProgramCache&) = delete;
    OpenGLProgramCache& operator=(const OpenGLProgramCache&) = delete;

    const OpenGLLinkedProgram* get(const std::string& shaderName);
    void clear();

private:
    struct Entry
    {
        std::unique_ptr<Program> vertex;
        std::unique_ptr<Program> fragment;
        OpenGLLinkedProgram linked;
    };

    ProgramFactory* m_programs = nullptr;
    std::unordered_map<std::string, Entry> m_entries;
};

} // namespace mh
