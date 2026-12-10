#pragma once

#include "MostlyHarmless/Matrix4.h"
#include "MostlyHarmless/Program.h"
#include "MostlyHarmless/Vector3.h"

#include <glad/gl.h>

#include <string>
#include <unordered_map>

namespace mh
{

class OpenGLProgram final : public Program
{
public:
    OpenGLProgram(std::string name, ProgramType type);
    ~OpenGLProgram() override;

    bool load() override;
    // A G-buffer vertex shader drawn once for each record of a buffer
    // (RenderSystem::drawMeshInstances): its uModel becomes an attribute read once an
    // instance, at kInstanceWorldLocation, and its uMVP that matrix under uInstanceViewProj.
    // Set before load.
    void setInstanced(bool instanced) { m_instanced = instanced; }
    // A vertex shader for draws that go in together (the renderer's batches): its uMVP and
    // its uModel (uWorld in the shadow shaders) are read from a buffer texture, one record
    // an instance (InstanceMatrices: world, then clip, a column a texel), starting at the
    // record uBatchBase. The clip matrix is the one the CPU made for the single draw, so
    // the depth is that draw's to the last bit. Set before load.
    void setBatched(bool batched) { m_batched = batched; }
    static constexpr int kInstanceWorldLocation = 9;
    void unload() override;
    const char* language() const override { return "glsl"; }

    GLuint shaderId() const { return m_shader; }

private:
    GLuint m_shader = 0;
    bool m_instanced = false;
    bool m_batched = false;
};

class OpenGLProgramFactory final : public ProgramFactory
{
public:
    const char* language() const override { return "glsl"; }
    Program* create(const std::string& name, ProgramType type) override;
    void destroy(Program* program) override;
};

// Linked GL program object (ogre-next GLSLMonolithicProgram).
class OpenGLLinkedProgram
{
public:
    bool link(const OpenGLProgram& vertex, const OpenGLProgram& fragment);
    void destroy();
    void bind() const;
    bool valid() const { return m_program != 0; }

    void setUniform(const char* name, const Matrix4& value) const;
    void setUniform(const char* name, const Matrix4* values, int count) const;
    void setUniform(const char* name, const vector3& value) const;
    void setUniform(const char* name, float value) const;
    void setUniform(const char* name, int value) const;
    void setUniform2f(const char* name, float x, float y) const;
    void setUniform4fv(const char* name, const float* values, int count) const;

private:
    GLint location(const char* name) const;

    GLuint m_program = 0;
    mutable std::unordered_map<std::string, GLint> m_locations;
};

} // namespace mh
