#pragma once

#include "MostlyHarmless/Api.h"

#include <filesystem>
#include <string>

namespace mh
{

enum class ProgramType
{
    Vertex,
    Fragment
};

// One GPU shader stage (vertex or fragment), matching ogre-next GpuProgram.
// Backends compile or load the stage; they do not link a full pipeline here.
class MH_API Program
{
public:
    virtual ~Program();

    const std::string& name() const { return m_name; }
    ProgramType type() const { return m_type; }

    void setSourceFile(const std::filesystem::path& path) { m_sourceFile = path; }
    const std::filesystem::path& sourceFile() const { return m_sourceFile; }

    virtual bool load() = 0;
    virtual void unload() = 0;
    bool isLoaded() const { return m_loaded; }

    virtual const char* language() const = 0;

protected:
    Program(std::string name, ProgramType type);
    void setLoaded(bool loaded) { m_loaded = loaded; }

private:
    std::string m_name;
    ProgramType m_type = ProgramType::Vertex;
    std::filesystem::path m_sourceFile;
    bool m_loaded = false;
};

class MH_API ProgramFactory
{
public:
    virtual ~ProgramFactory();
    virtual const char* language() const = 0;
    virtual Program* create(const std::string& name, ProgramType type) = 0;
    virtual void destroy(Program* program) = 0;
};

} // namespace mh
