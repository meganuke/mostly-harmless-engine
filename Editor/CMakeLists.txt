include(FetchContent)

FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.8-docking
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(imgui)
if (NOT imgui_POPULATED)
    FetchContent_Populate(imgui)
endif()

FetchContent_Declare(
    imguizmo
    GIT_REPOSITORY https://github.com/CedricGuillemet/ImGuizmo.git
    GIT_TAG master
    GIT_SHALLOW TRUE
)
FetchContent_GetProperties(imguizmo)
if (NOT imguizmo_POPULATED)
    FetchContent_Populate(imguizmo)
endif()

# Assimp is its own library beside the editor, loaded when a mesh is imported (BlendImport):
# LoadLibrary on Windows, dlopen on Linux and macOS. Skip FetchContent elsewhere.
if (WIN32 OR UNIX)
    set(MH_EDITOR_ASSIMP ON)
else()
    set(MH_EDITOR_ASSIMP OFF)
endif()
if (MH_EDITOR_ASSIMP)
    set(ASSIMP_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_ASSIMP_TOOLS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_INSTALL OFF CACHE BOOL "" FORCE)
    set(ASSIMP_WARNINGS_AS_ERRORS OFF CACHE BOOL "" FORCE)
    set(ASSIMP_INJECT_DEBUG_POSTFIX ON CACHE BOOL "" FORCE)
    # In-tree mesh importers (obj, gltf, dae, stl, ply, and the rest). USD is off:
    # it clones tinyusdz during configure.
    set(ASSIMP_BUILD_ALL_IMPORTERS_BY_DEFAULT ON CACHE BOOL "" FORCE)
    set(ASSIMP_BUILD_USD_IMPORTER OFF CACHE BOOL "" FORCE)
    set(ASSIMP_NO_EXPORT ON CACHE BOOL "" FORCE)

    set(_mh_saved_shared ${BUILD_SHARED_LIBS})
    set(BUILD_SHARED_LIBS ON CACHE BOOL "" FORCE)
    FetchContent_Declare(
        assimp
        GIT_REPOSITORY https://github.com/assimp/assimp.git
        GIT_TAG v5.4.3
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(assimp)
    # Assimp 5.4.3 puts /bigobj on Importer/IFC/... and only if ASSIMP_BUILD_IFC_IMPORTER
    # is set. The importer macro compiles AssetLib/IFC and does not define that variable,
    # so the generated readers hit C1128 (too many COFF sections) in Debug.
    if (MSVC AND TARGET assimp)
        set_source_files_properties(
            "${assimp_SOURCE_DIR}/code/AssetLib/IFC/IFCReaderGen1_2x3.cpp"
            "${assimp_SOURCE_DIR}/code/AssetLib/IFC/IFCReaderGen2_2x3.cpp"
            TARGET_DIRECTORY assimp
            PROPERTIES COMPILE_FLAGS "/bigobj")
    endif()
    set(BUILD_SHARED_LIBS ${_mh_saved_shared} CACHE BOOL "" FORCE)
endif()

set(EDITOR_SOURCES
    src/main.cpp
    src/Editor.cpp
    src/EditorDetail.h
    src/EditorInspector.cpp
    src/EditorViewport.cpp
    src/EditorUi.cpp
    src/EditorContentBrowser.cpp
    src/EditorAgent.cpp
    src/Editor.h
    src/ProjectLibrary.cpp
    src/ProjectLibrary.h
    src/AssetUse.cpp
    src/AssetUse.h
    src/ProjectFolder.cpp
    src/ProjectFolder.h
    src/GameBuild.cpp
    src/GameBuild.h
    src/NativeDialog.cpp
    src/NativeDialog.h
    src/BlendImport.cpp
    src/BlendImport.h
    src/BlendFile.cpp
    src/BlendFile.h
    src/ImageCook.cpp
    src/ImageCook.h
    src/TextureCompress.cpp
    src/TextureCompress.h
    src/PrimitiveMesh.cpp
    src/PrimitiveMesh.h
    src/BehaviourModule.cpp
    src/BehaviourModule.h
    src/McpHost.cpp
    src/McpHost.h
    src/McpCommands.cpp
    src/AgentProcess.cpp
    src/AgentProcess.h
    src/AgentClient.cpp
    src/AgentClient.h
    src/AgentSettings.cpp
    src/AgentSettings.h
    src/AgentPanel.cpp
    src/AgentPanel.h
    src/EditorRemoteDebug.cpp
    src/EditorRemoteDebug.h
    src/RemoteDebugLink.cpp
    src/RemoteDebugLink.h
    src/RemoteDebugView.cpp
    src/RemoteDebugView.h
    src/ProjectFileMove.cpp
    src/ProjectFileMove.h
    src/LocalPort.cpp
    src/LocalPort.h
    src/ProjectStart.cpp
    src/ProjectStart.h
    src/ProjectStartWindow.cpp
    src/ProjectStartWindow.h
    src/UiAtlasPack.cpp
    src/PuppetEdit.cpp
    src/EditorPuppet.cpp
    src/InochiImport.cpp
    src/PuppetImport.cpp
    src/VideoImport.cpp
    src/VideoImport.h
    src/UiAtlasPack.h
    engine.json
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${imguizmo_SOURCE_DIR}/src/ImGuizmo.cpp
)

add_executable(Editor ${EDITOR_SOURCES})

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    src/main.cpp
    src/Editor.cpp
    src/EditorDetail.h
    src/EditorInspector.cpp
    src/EditorViewport.cpp
    src/EditorUi.cpp
    src/EditorContentBrowser.cpp
    src/Editor.h
    src/ProjectLibrary.cpp
    src/ProjectLibrary.h
    src/AssetUse.cpp
    src/AssetUse.h
    src/ProjectFolder.cpp
    src/ProjectFolder.h
    src/GameBuild.cpp
    src/GameBuild.h
    src/NativeDialog.cpp
    src/NativeDialog.h
    src/BlendImport.cpp
    src/BlendImport.h
    src/BlendFile.cpp
    src/BlendFile.h
    src/ImageCook.cpp
    src/ImageCook.h
    src/TextureCompress.cpp
    src/TextureCompress.h
    src/PrimitiveMesh.cpp
    src/PrimitiveMesh.h
    src/BehaviourModule.cpp
    src/BehaviourModule.h
    src/McpHost.cpp
    src/McpHost.h
    src/McpCommands.cpp
    src/AgentProcess.cpp
    src/AgentProcess.h
    src/AgentClient.cpp
    src/AgentClient.h
    src/AgentSettings.cpp
    src/AgentSettings.h
    src/AgentPanel.cpp
    src/AgentPanel.h
    src/EditorAgent.cpp
    src/EditorRemoteDebug.cpp
    src/EditorRemoteDebug.h
    src/RemoteDebugLink.cpp
    src/RemoteDebugLink.h
    src/RemoteDebugView.cpp
    src/RemoteDebugView.h
    src/ProjectFileMove.cpp
    src/ProjectFileMove.h
    src/LocalPort.cpp
    src/LocalPort.h
    src/ProjectStart.cpp
    src/ProjectStart.h
    src/ProjectStartWindow.cpp
    src/ProjectStartWindow.h
    src/UiAtlasPack.cpp
    src/PuppetEdit.cpp
    src/EditorPuppet.cpp
    src/InochiImport.cpp
    src/PuppetImport.cpp
    src/VideoImport.cpp
    src/VideoImport.h
    src/UiAtlasPack.h
    engine.json
)

target_include_directories(Editor PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/backends
    ${imguizmo_SOURCE_DIR}/src
)
if (MH_EDITOR_ASSIMP)
    target_include_directories(Editor PRIVATE
        ${assimp_SOURCE_DIR}/include
        ${assimp_BINARY_DIR}/include
    )
endif()

if (WIN32)
    target_sources(Editor PRIVATE "${CMAKE_SOURCE_DIR}/Engine/resources/app.rc")
endif()

target_link_libraries(Editor PRIVATE MostlyHarmless nlohmann_json::nlohmann_json)
if (WIN32)
    target_link_libraries(Editor PRIVATE opengl32 comdlg32 shell32 ws2_32 ole32 uuid windowscodecs)
elseif (UNIX AND NOT APPLE)
    # The five OpenGL 1.1 calls the editor declares itself (Editor.cpp) come from libGL here.
    set(OpenGL_GL_PREFERENCE GLVND)
    find_package(OpenGL REQUIRED)
    target_link_libraries(Editor PRIVATE OpenGL::GL ${CMAKE_DL_LIBS})
elseif (APPLE)
    # The same calls come from the system's OpenGL framework.
    target_link_libraries(Editor PRIVATE "-framework OpenGL")
endif()
add_dependencies(Editor MostlyHarmlessSpirv)
if (MH_EDITOR_ASSIMP)
    add_dependencies(Editor assimp)
endif()

target_compile_definitions(Editor PRIVATE IMGUI_DEFINE_MATH_OPERATORS)

if (MSVC)
    target_compile_options(Editor PRIVATE /W4 /wd4251 /wd4275 /utf-8)
    # Windows subsystem so starting Editor.exe does not open a console.
    # mainCRTStartup keeps int main as the entry.
    target_link_options(Editor PRIVATE "/SUBSYSTEM:WINDOWS" "/ENTRY:mainCRTStartup")
endif()

set_target_properties(Editor PROPERTIES
    FOLDER Editor
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/Editor
    VS_DEBUGGER_WORKING_DIRECTORY $<TARGET_FILE_DIR:Editor>
)

add_custom_command(TARGET Editor POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        ${CMAKE_CURRENT_SOURCE_DIR}/engine.json
        $<TARGET_FILE_DIR:Editor>/engine.json
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_SOURCE_DIR}/Engine/shaders
        $<TARGET_FILE_DIR:Editor>/shaders
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${MH_VK_SPV_DIR}
        $<TARGET_FILE_DIR:Editor>/shaders/vulkan
)

if (WIN32)
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Editor>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Editor>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:assimp>
            $<TARGET_FILE_DIR:Editor>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Editor>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Editor>/LICENSE-OpenAL-Soft.txt
    )
    mh_copy_vc_runtime(Editor)
elseif (UNIX AND NOT APPLE)
    # The same libraries beside the editor, under the names the loader asks for (their SONAMEs).
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:SDL2::SDL2>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:MostlyHarmless>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:OpenAL>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:assimp>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:assimp>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Editor>/LICENSE-OpenAL-Soft.txt
    )
elseif (APPLE)
    # macOS: the same, under the names the programs ask for (@rpath/<file>).
    add_custom_command(TARGET Editor POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:SDL2::SDL2>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:SDL2::SDL2>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:MostlyHarmless>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:MostlyHarmless>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:OpenAL>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:OpenAL>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_FILE:assimp>
            $<TARGET_FILE_DIR:Editor>/$<TARGET_SONAME_FILE_NAME:assimp>
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            ${CMAKE_SOURCE_DIR}/licenses/OpenAL-Soft.txt
            $<TARGET_FILE_DIR:Editor>/LICENSE-OpenAL-Soft.txt
    )
    mh_copy_vulkan_runtime(Editor OFF)
endif()

# Side cooker. Does not link the editor, so it can run while Editor.exe is open.
add_executable(BlendCook src/BlendCookMain.cpp src/BlendFile.cpp src/BlendFile.h)
target_include_directories(BlendCook PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(BlendCook PRIVATE MostlyHarmless nlohmann_json::nlohmann_json)
if (MSVC)
    target_compile_options(BlendCook PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()
set_target_properties(BlendCook PROPERTIES
    FOLDER Editor
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/Editor
)

# The tests of what the agent panel is built on (AgentProcess, AgentClient, AgentSettings). The
# program plays the agent on the other side too, so they need none installed; they open no
# window and do not link the editor.
add_executable(AgentTests
    tests/AgentTests.cpp
    src/AgentProcess.cpp
    src/AgentProcess.h
    src/AgentClient.cpp
    src/AgentClient.h
    src/AgentSettings.cpp
    src/AgentSettings.h
)
target_include_directories(AgentTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(AgentTests PRIVATE nlohmann_json::nlohmann_json)
if (UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(AgentTests PRIVATE Threads::Threads)
endif()
if (MSVC)
    target_compile_options(AgentTests PRIVATE /W4 /utf-8)
endif()
set_target_properties(AgentTests PROPERTIES FOLDER Editor)
add_test(NAME AgentTests COMMAND AgentTests)

# The tests of the editor's own pieces that need neither its window nor the engine: who uses
# a material or a mesh (AssetUse, which reads the library's types from their header), the connection
# to a running game and what the Remote debugger panel asks over it (RemoteDebugLink,
# RemoteDebugView), a file of the project moved with the JSON that names it
# (ProjectFileMove), whether a port of this computer is taken (LocalPort), and the agent
# panel (AgentPanel) and the start window (ProjectStart), drawn by ImGui with
# no window and no GPU behind it (tests/UiHarness). ImGui is compiled here a second time,
# with tests/TestImConfig.h: its assertions fail a test, and it tells of the items it lays
# out. The panel is drawn against the simulated agent, which is AgentTests beside it.
add_executable(EditorTests
    tests/EditorTests.cpp
    tests/UiHarness.cpp
    tests/UiHarness.h
    tests/TestImConfig.h
    src/AgentProcess.cpp
    src/AgentProcess.h
    src/AgentClient.cpp
    src/AgentClient.h
    src/AgentSettings.cpp
    src/AgentSettings.h
    src/AgentPanel.cpp
    src/AgentPanel.h
    src/AssetUse.cpp
    src/AssetUse.h
    src/RemoteDebugLink.cpp
    src/RemoteDebugLink.h
    src/RemoteDebugView.cpp
    src/RemoteDebugView.h
    src/ProjectFileMove.cpp
    src/ProjectFileMove.h
    src/LocalPort.cpp
    src/LocalPort.h
    src/ProjectStart.cpp
    src/ProjectStart.h
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
)
target_include_directories(EditorTests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/src
    ${CMAKE_CURRENT_SOURCE_DIR}/tests
    ${CMAKE_SOURCE_DIR}/Engine/include
    ${CMAKE_SOURCE_DIR}/Engine/third_party/stb
    ${imgui_SOURCE_DIR}
)
target_compile_definitions(EditorTests PRIVATE
    IMGUI_DEFINE_MATH_OPERATORS
    "IMGUI_USER_CONFIG=\"TestImConfig.h\""
)
target_link_libraries(EditorTests PRIVATE nlohmann_json::nlohmann_json)
if (WIN32)
    target_link_libraries(EditorTests PRIVATE ws2_32)
endif()
if (UNIX)
    find_package(Threads REQUIRED)
    target_link_libraries(EditorTests PRIVATE Threads::Threads)
endif()
if (MSVC)
    # 4251 and 4275 are the engine's headers, read for the library's types: as its other users.
    target_compile_options(EditorTests PRIVATE /W4 /wd4251 /wd4275 /utf-8)
endif()
add_dependencies(EditorTests AgentTests)
set_target_properties(EditorTests PROPERTIES FOLDER Editor)
add_test(NAME EditorTests COMMAND EditorTests)

# The launcher a distribution has in its base folder (tools/make_release.cmake copies it
# there): the editor's icon, and it starts build/bin/Editor/<config>/Editor.exe beside it.
# Static runtime, so it needs nothing installed.
if (WIN32)
    add_executable(EditorLauncher WIN32 src/LauncherMain.cpp "${CMAKE_SOURCE_DIR}/Engine/resources/app.rc")
    set_target_properties(EditorLauncher PROPERTIES
        FOLDER Editor
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin/Launcher
    )
    target_compile_definitions(EditorLauncher PRIVATE UNICODE _UNICODE)
endif()
