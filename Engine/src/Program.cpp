#include "MostlyHarmless/Program.h"

namespace mh
{

Program::Program(std::string name, ProgramType type)
    : m_name(std::move(name))
    , m_type(type)
{
}

Program::~Program() = default;

ProgramFactory::~ProgramFactory() = default;

} // namespace mh
