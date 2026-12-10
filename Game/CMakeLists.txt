# Game.exe is the engine runtime. Behaviour classes belong to the game project.
# That project has its own solution under Behaviours/. This file only publishes
# the import library a finished engine build already produced.
if (NOT json_SOURCE_DIR OR NOT SDL2_SOURCE_DIR)
    message(FATAL_ERROR "Behaviour host needs the json and SDL2 checkouts")
endif()
file(TO_CMAKE_PATH "${CMAKE_SOURCE_DIR}" MH_HOST_ENGINE)
file(TO_CMAKE_PATH "${CMAKE_BINARY_DIR}" MH_HOST_BUILD)
file(TO_CMAKE_PATH "${json_SOURCE_DIR}/include" MH_HOST_JSON)
file(TO_CMAKE_PATH "${SDL2_SOURCE_DIR}/include" MH_HOST_SDL)
# Told from the build folder, so the file this writes does not name this machine.
file(RELATIVE_PATH MH_HOST_ENGINE_REL "${CMAKE_BINARY_DIR}" "${CMAKE_SOURCE_DIR}")
file(RELATIVE_PATH MH_HOST_JSON_REL "${CMAKE_BINARY_DIR}" "${json_SOURCE_DIR}/include")
file(RELATIVE_PATH MH_HOST_SDL_REL "${CMAKE_BINARY_DIR}" "${SDL2_SOURCE_DIR}/include")
configure_file(
    ${CMAKE_CURRENT_SOURCE_DIR}/behaviour-host.cmake.in
    ${CMAKE_BINARY_DIR}/mh-behaviour-host.cmake
    @ONLY)

set(GAME_SOURCES
    src/main.cpp
    src/CrashReport.cpp
    src/CrashReport.h
    src/Game.cpp
    src/Game.h
    src/GameDebug.cpp
    src/DebugHost.cpp
    src/DebugHost.h
    engine.json
)

add_executable(Game ${GAME_SOURCES})

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${GAME_SOURCES})

if (WIN32)
    target_sources(Game PRIVATE "${CMAKE_SOURCE_DIR}/Engine/resources/app.rc")
endif()

target_include_directories(Game PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

# Game loads GameBehaviours.dll from the open project. It does not import that DLL.
target_link_libraries(Game PRIVATE MostlyHarmless)
if (WIN32)
    target_link_libraries(Game PRIVATE shell32 ws2_32)
endif()
add_dependencies(Game MostlyHarmlessSpirv)

if (MSVC)
    target_compile_options(Game PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()

set_target_properties(Game PROPERTIES
    FOLDER Game
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/Game
    VS_DEBUGGER_WORKING_DIRECTORY $<TARGET_FILE_DIR:Game>
)

add_custom_command(TARGET Game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/engine.json
        $<TARGET_FILE_DIR:Game>/engine.json
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/Engine/shaders
        $<TARGET_FILE_DIR:Game>/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${MH_VK_SPV_DIR}
        $<TARGET_FILE_DIR:Game>/shaders/vulkan
    COMMAND ${CMAKE_COMMAND} -E make_directory
        $<TARGET_FILE_DIR:Game>/ui/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/Content/ui/fonts/DejaVuSans.ttf
        $<TARGET_FILE_DIR:Game>/ui/fonts/DejaVuSans.ttf
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/Content/ui/fonts/DejaVuSans.LICENSE.txt
        $<TARGET_FILE_DIR:Game>/ui/fonts/DejaVuSans.LICENSE.txt
    # The notices of the libraries a game ships with. Build Game copies them into the package.
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_SOURCE_DIR}/THIRD_PARTY.md
        $<TARGET_FILE_DIR:Game>/THIRD_PARTY.md
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/licenses
        $<TARGET_FILE_DIR:Game>/licenses
)

if (WIN32)
    add_custom_command(TARGET Game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Game>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Game>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Game>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Game>/LICENSE-OpenAL-Soft.txt
    )
    # Defined by the engine's own CMakeLists; a distribution already has them in this folder.
    if (COMMAND mh_copy_vc_runtime)
        mh_copy_vc_runtime(Game)
    endif()
elseif (UNIX AND NOT APPLE)
    # The same libraries beside the player, under the names the loader asks for (their SONAMEs),
    # so the folder runs wherever it is copied to: the player looks beside itself ($ORIGIN).
    add_custom_command(TARGET Game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Game>/$<TARGET_SONAME_FILE_NAME:SDL2::SDL2>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Game>/$<TARGET_SONAME_FILE_NAME:MostlyHarmless>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Game>/$<TARGET_SONAME_FILE_NAME:OpenAL>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Game>/LICENSE-OpenAL-Soft.txt
    )
elseif (APPLE)
    # macOS: the same, under the names the programs ask for (@rpath/<file>); the player looks
    # beside itself (@loader_path).
    add_custom_command(TARGET Game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Game>/$<TARGET_SONAME_FILE_NAME:SDL2::SDL2>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Game>/$<TARGET_SONAME_FILE_NAME:MostlyHarmless>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Game>/$<TARGET_SONAME_FILE_NAME:OpenAL>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Game>/LICENSE-OpenAL-Soft.txt
    )
    # And Vulkan: the loader the engine links and MoltenVK, which Build Game puts in a game.
    mh_copy_vulkan_runtime(Game ON)
endif()
