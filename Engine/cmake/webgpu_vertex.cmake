# Turns one Vulkan vertex shader into the WebGPU compile input.
# WebGPU clip Y is up. This glslang build's --invert-y flag does not change
# GLSL SPIR-V, so the compile renames main and negates gl_Position.y once.
if (NOT SOURCE OR NOT OUTPUT)
    message(FATAL_ERROR "webgpu_vertex.cmake needs SOURCE and OUTPUT")
endif()

file(READ "${SOURCE}" text)
string(REGEX MATCHALL "void main\\(\\)" matches "${text}")
list(LENGTH matches count)
if (NOT count EQUAL 1)
    message(FATAL_ERROR "WebGPU vertex compile expected one void main() in ${SOURCE}")
endif()
string(REPLACE "void main()" "void mh_vertex_main()" text "${text}")
set(text "${text}

void main()
{
    mh_vertex_main();
    gl_Position.y = -gl_Position.y;
}
")
file(WRITE "${OUTPUT}" "${text}")
