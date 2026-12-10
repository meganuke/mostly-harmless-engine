add_executable(Bench
    src/main.cpp
    src/Report.cpp
    src/Session.cpp
    src/Rig.cpp
    src/Cases.cpp
    src/CasesCpu.cpp
    src/CasesGpu.cpp
)

target_include_directories(Bench PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_SOURCE_DIR}/Engine/src
)

target_link_libraries(Bench PRIVATE MostlyHarmless)
add_dependencies(Bench MostlyHarmlessSpirv)

string(REPLACE "\\" "/" MH_SOURCE_DIR_FWD "${CMAKE_SOURCE_DIR}")
target_compile_definitions(Bench PRIVATE "MH_SOURCE_DIR=\"${MH_SOURCE_DIR_FWD}\"")

if (MSVC)
    target_compile_options(Bench PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()

set_target_properties(Bench PROPERTIES
    FOLDER Bench
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/Bench
    VS_DEBUGGER_WORKING_DIRECTORY $<TARGET_FILE_DIR:Bench>
)

add_custom_command(TARGET Bench POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/Engine/shaders
        $<TARGET_FILE_DIR:Bench>/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${MH_VK_SPV_DIR}
        $<TARGET_FILE_DIR:Bench>/shaders/vulkan
    COMMAND ${CMAKE_COMMAND} -E make_directory
        $<TARGET_FILE_DIR:Bench>/ui/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/Content/ui/fonts/DejaVuSans.ttf
        $<TARGET_FILE_DIR:Bench>/ui/fonts/DejaVuSans.ttf
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/Content/ui/fonts/DejaVuSans.LICENSE.txt
        $<TARGET_FILE_DIR:Bench>/ui/fonts/DejaVuSans.LICENSE.txt
)

if (WIN32)
    add_custom_command(TARGET Bench POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Bench>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Bench>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Bench>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Bench>/LICENSE-OpenAL-Soft.txt
    )
endif()

# The WebGPU renderer ("Bench webgpu ..."): its DLL, the DXC libraries Dawn loads beside it, and
# its WGSL shaders, all from the folder the WebGPU target builds into.
if (WIN32 AND TARGET MostlyHarmlessWebGpu)
    add_dependencies(Bench MostlyHarmlessWebGpu)
    add_custom_command(TARGET Bench POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmlessWebGpu>
            $<TARGET_FILE_DIR:Bench>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/dxcompiler.dll
            $<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/dxil.dll
            $<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/d3dcompiler_47.dll
            $<TARGET_FILE_DIR:Bench>
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            $<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu
            $<TARGET_FILE_DIR:Bench>/shaders/webgpu
    )
elseif (TARGET MostlyHarmlessWebGpu)
    # Linux: the library and its shaders. Dawn needs no compiler library beside it there.
    add_dependencies(Bench MostlyHarmlessWebGpu)
    add_custom_command(TARGET Bench POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmlessWebGpu>
            $<TARGET_FILE_DIR:Bench>
        COMMAND ${CMAKE_COMMAND} -E copy_directory
            $<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu
            $<TARGET_FILE_DIR:Bench>/shaders/webgpu
    )
endif()
