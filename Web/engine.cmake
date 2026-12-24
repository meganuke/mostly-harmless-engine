# The engine as the browser builds it: Jolt, the engine's own sources and how they are
# compiled. Included by Web/CMakeLists.txt, which compiles them into a project's player, and by
# Web/EngineLib/CMakeLists.txt, which compiles them once into the library a distribution
# carries. MH_ENGINE_DIR is set by whoever includes this.

set(JOLT_SRC "${MH_ENGINE_DIR}/build/_deps/joltphysics-src")
if(NOT EXISTS "${JOLT_SRC}/Build/CMakeLists.txt")
    message(FATAL_ERROR "Jolt sources were not found at ${JOLT_SRC}. Configure the Windows preset once so the dependency is present.")
endif()

set(DOUBLE_PRECISION OFF CACHE BOOL "" FORCE)
set(GENERATE_DEBUG_SYMBOLS OFF CACHE BOOL "" FORCE)
set(OVERRIDE_CXX_FLAGS OFF CACHE BOOL "" FORCE)
set(CROSS_PLATFORM_DETERMINISTIC OFF CACHE BOOL "" FORCE)
set(INTERPROCEDURAL_OPTIMIZATION OFF CACHE BOOL "" FORCE)
set(FLOATING_POINT_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(CPP_EXCEPTIONS_ENABLED OFF CACHE BOOL "" FORCE)
set(CPP_RTTI_ENABLED OFF CACHE BOOL "" FORCE)
set(OBJECT_LAYER_BITS 16 CACHE STRING "" FORCE)
set(ENABLE_ALL_WARNINGS OFF CACHE BOOL "" FORCE)
set(ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
set(ENABLE_OBJECT_STREAM OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
set(JPH_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(DEBUG_RENDERER_IN_DEBUG_AND_RELEASE ON CACHE BOOL "" FORCE)
# Ninja has no Debug/Release config, so the Debug/Release generator expression
# never defines JPH_DEBUG_RENDERER. The engine debug drawer includes that header.
set(DEBUG_RENDERER_IN_DISTRIBUTION ON CACHE BOOL "" FORCE)
set(PROFILER_IN_DEBUG_AND_RELEASE OFF CACHE BOOL "" FORCE)
set(PROFILER_IN_DISTRIBUTION OFF CACHE BOOL "" FORCE)
set(JPH_USE_DX12 OFF CACHE BOOL "" FORCE)
set(JPH_USE_VK OFF CACHE BOOL "" FORCE)
set(JPH_USE_MTL OFF CACHE BOOL "" FORCE)
set(JPH_USE_CPU_COMPUTE OFF CACHE BOOL "" FORCE)
set(USE_SSE4_1 OFF CACHE BOOL "" FORCE)
set(USE_SSE4_2 OFF CACHE BOOL "" FORCE)
set(USE_AVX OFF CACHE BOOL "" FORCE)
set(USE_AVX2 OFF CACHE BOOL "" FORCE)
set(USE_AVX512 OFF CACHE BOOL "" FORCE)
set(USE_LZCNT OFF CACHE BOOL "" FORCE)
set(USE_TZCNT OFF CACHE BOOL "" FORCE)
set(USE_F16C OFF CACHE BOOL "" FORCE)
set(USE_FMADD OFF CACHE BOOL "" FORCE)
set(USE_WASM_SIMD ON CACHE BOOL "" FORCE)
set(JPH_USE_WASM64 OFF CACHE BOOL "" FORCE)
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(TARGET_VIEWER OFF CACHE BOOL "" FORCE)
add_subdirectory("${JOLT_SRC}/Build" "${CMAKE_BINARY_DIR}/jolt")
if(TARGET Jolt)
    target_compile_definitions(Jolt PUBLIC JPH_USE_SSE4_1 JPH_USE_SSE4_2)
    # Ninja is configured with no build type, and Jolt takes its optimization from the build
    # type: without this it is compiled with none.
    target_compile_options(Jolt PRIVATE -O2)
endif()

# Recast and Detour, for the navigation mesh (Engine/src/NavMesh.cpp): their sources, fetched
# by the Windows configure like Jolt's, compiled in with the engine's.
set(RECAST_SRC "${MH_ENGINE_DIR}/build/_deps/recastnavigation-src")
if(NOT EXISTS "${RECAST_SRC}/Recast/Include/Recast.h")
    message(FATAL_ERROR "Recast sources were not found at ${RECAST_SRC}. Configure the Windows preset once so the dependency is present.")
endif()
file(GLOB MH_RECAST_SOURCES "${RECAST_SRC}/Recast/Source/*.cpp" "${RECAST_SRC}/Detour/Source/*.cpp")

# The engine sources the player links. The list is this file's own, not Engine/CMakeLists.txt's:
# a new engine .cpp that the player's code calls has to be added here, or everything compiles
# and the link stops on undefined symbols. The OpenGL and Vulkan renderers and the desktop
# audio stay out.
set(MH_ENGINE_SOURCES
    ${MH_ENGINE_DIR}/Engine/src/AnimationClip.cpp
    ${MH_ENGINE_DIR}/Engine/src/Animator.cpp
    ${MH_ENGINE_DIR}/Engine/src/StateMachine.cpp
    ${MH_ENGINE_DIR}/Engine/src/Asset.cpp
    ${MH_ENGINE_DIR}/Engine/src/Audio/AudioWeb.cpp
    ${MH_ENGINE_DIR}/Engine/src/Audio/StbVorbis.cpp
    ${MH_ENGINE_DIR}/Engine/src/BaseGame.cpp
    ${MH_ENGINE_DIR}/Engine/src/BehaviourSystem.cpp
    ${MH_ENGINE_DIR}/Engine/src/BehaviourRegistry.cpp
    ${MH_ENGINE_DIR}/Engine/src/Camera.cpp
    ${MH_ENGINE_DIR}/Engine/src/CharacterController.cpp
    ${MH_ENGINE_DIR}/Engine/src/Collider.cpp
    ${MH_ENGINE_DIR}/Engine/src/Files.cpp
    ${MH_ENGINE_DIR}/Engine/src/SaveData.cpp
    ${MH_ENGINE_DIR}/Engine/src/Joint.cpp
    ${MH_ENGINE_DIR}/Engine/src/Vehicle.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ragdoll.cpp
    ${MH_ENGINE_DIR}/Engine/src/Config.cpp
    ${MH_ENGINE_DIR}/Engine/src/Lod.cpp
    ${MH_ENGINE_DIR}/Engine/src/Decal.cpp
    ${MH_ENGINE_DIR}/Engine/src/EventBus.cpp
    ${MH_ENGINE_DIR}/Engine/src/FramePass.cpp
    ${MH_ENGINE_DIR}/Engine/src/GameObject.cpp
    ${MH_ENGINE_DIR}/Engine/src/GpuBuffer.cpp
    ${MH_ENGINE_DIR}/Engine/src/GpuTexture.cpp
    ${MH_ENGINE_DIR}/Engine/src/Hardware.cpp
    ${MH_ENGINE_DIR}/Engine/src/Jobs.cpp
    ${MH_ENGINE_DIR}/Engine/src/Cloth.cpp
    ${MH_ENGINE_DIR}/Engine/src/SoftBody.cpp
    ${MH_ENGINE_DIR}/Engine/src/SoftBodyShapes.cpp
    ${MH_ENGINE_DIR}/Engine/src/SpringBones.cpp
    ${MH_ENGINE_DIR}/Engine/src/TailAnimator.cpp
    ${MH_ENGINE_DIR}/Engine/src/TailSkin.cpp
    ${MH_ENGINE_DIR}/Engine/src/Wind.cpp
    ${MH_ENGINE_DIR}/Engine/src/Import/StbImageImporter.cpp
    ${MH_ENGINE_DIR}/Engine/src/Import/TextureCodec.cpp
    ${MH_ENGINE_DIR}/Engine/src/Input.cpp
    ${MH_ENGINE_DIR}/Engine/src/InputMap.cpp
    ${MH_ENGINE_DIR}/Engine/src/InputRouter.cpp
    ${MH_ENGINE_DIR}/Engine/src/Localization.cpp
    ${MH_ENGINE_DIR}/Engine/src/Video.cpp
    ${MH_ENGINE_DIR}/Engine/src/VideoPlayer.cpp
    ${MH_ENGINE_DIR}/Engine/src/CameraScreen.cpp
    ${MH_ENGINE_DIR}/Engine/src/MeshInstances.cpp
    ${MH_ENGINE_DIR}/Engine/src/InstanceBatch.cpp
    ${MH_ENGINE_DIR}/Engine/src/Destructible.cpp
    ${MH_ENGINE_DIR}/Engine/src/Fracture.cpp
    ${MH_ENGINE_DIR}/Engine/src/Rubble.cpp
    ${MH_ENGINE_DIR}/Engine/src/VirtualMesh.cpp
    ${MH_ENGINE_DIR}/Engine/src/VirtualGeometry.cpp
    ${MH_ENGINE_DIR}/Engine/src/Navigation.cpp
    ${MH_ENGINE_DIR}/Engine/src/NavMesh.cpp
    ${MH_ENGINE_DIR}/Engine/src/DungeonBuilder.cpp
    ${MH_ENGINE_DIR}/Engine/src/CityBuilder.cpp
    ${MH_ENGINE_DIR}/Engine/src/Cutscene.cpp
    ${MH_ENGINE_DIR}/Engine/src/Log.cpp
    ${MH_ENGINE_DIR}/Engine/src/Layer.cpp
    ${MH_ENGINE_DIR}/Engine/src/Mesh.cpp
    ${MH_ENGINE_DIR}/Engine/src/Matrix4.cpp
    ${MH_ENGINE_DIR}/Engine/src/Material.cpp
    ${MH_ENGINE_DIR}/Engine/src/FaceShade.cpp
    ${MH_ENGINE_DIR}/Engine/src/Node.cpp
    ${MH_ENGINE_DIR}/Engine/src/NodeObject.cpp
    ${MH_ENGINE_DIR}/Engine/src/FogFluid.cpp
    ${MH_ENGINE_DIR}/Engine/src/LineRenderer.cpp
    ${MH_ENGINE_DIR}/Engine/src/ReactiveFog.cpp
    ${MH_ENGINE_DIR}/Engine/src/Swarm.cpp
    ${MH_ENGINE_DIR}/Engine/src/SwarmRagdoll.cpp
    ${MH_ENGINE_DIR}/Engine/src/LiquidVolume.cpp
    ${MH_ENGINE_DIR}/Engine/src/ExpressionRig.cpp
    ${MH_ENGINE_DIR}/Engine/src/PuppetAsset.cpp
    ${MH_ENGINE_DIR}/Engine/src/Puppet.cpp
    ${MH_ENGINE_DIR}/Engine/src/LiquidSurface.cpp
    ${MH_ENGINE_DIR}/Engine/src/Physics/GroundBake.cpp
    ${MH_ENGINE_DIR}/Engine/src/Physics/Buoyancy.cpp
    ${MH_ENGINE_DIR}/Engine/src/AnimCurve.cpp
    ${MH_ENGINE_DIR}/Engine/src/ParticleEmitter.cpp
    ${MH_ENGINE_DIR}/Engine/src/Physics/JoltContext.cpp
    ${MH_ENGINE_DIR}/Engine/src/Physics/JoltDebugRenderer.cpp
    ${MH_ENGINE_DIR}/Engine/src/Physics/JoltLayers.cpp
    ${MH_ENGINE_DIR}/Engine/src/Physics/PhysicsWorld.cpp
    ${MH_ENGINE_DIR}/Engine/src/Platform.cpp
    ${MH_ENGINE_DIR}/Engine/src/PostProcess.cpp
    ${MH_ENGINE_DIR}/Engine/src/VisualStyle.cpp
    ${MH_ENGINE_DIR}/Engine/src/Program.cpp
    ${MH_ENGINE_DIR}/Engine/src/Quaternion.cpp
    ${MH_ENGINE_DIR}/Engine/src/RenderSystem.cpp
    ${MH_ENGINE_DIR}/Engine/src/Sound.cpp
    ${MH_ENGINE_DIR}/Engine/src/Sprite.cpp
    ${MH_ENGINE_DIR}/Engine/src/Tilemap.cpp
    ${MH_ENGINE_DIR}/Engine/src/Terrain.cpp
    ${MH_ENGINE_DIR}/Engine/src/Scene.cpp
    ${MH_ENGINE_DIR}/Engine/src/SkyImage.cpp
    ${MH_ENGINE_DIR}/Engine/src/SceneManager.cpp
    ${MH_ENGINE_DIR}/Engine/src/Timer.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiAtlas.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiButton.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiCanvas.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiDocument.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiFont.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiInput.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiLabel.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiGeometry.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiHost.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiPanel.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiScrollView.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiSlider.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiSprite.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiPuppet.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiVideo.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiToggle.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiTooltip.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiTween.cpp
    ${MH_ENGINE_DIR}/Engine/src/Ui/UiWidget.cpp
    ${MH_ENGINE_DIR}/Engine/src/Texture.cpp
    ${MH_ENGINE_DIR}/Engine/src/Window.cpp
    ${MH_ENGINE_DIR}/Engine/src/WebInput.cpp
    ${MH_ENGINE_DIR}/Engine/src/Render/GpuLost.cpp
    ${MH_ENGINE_DIR}/Engine/src/Render/MeshDrawPlan.cpp
    ${MH_ENGINE_DIR}/Engine/src/Render/ShadowAtlas.cpp
    ${MH_ENGINE_DIR}/Engine/src/Render/ShadowMaps.cpp
    ${MH_ENGINE_DIR}/Engine/src/Render/TemporalJitter.cpp
    ${MH_ENGINE_DIR}/Engine/src/Render/WebGpu/WebGpuRenderSystem.cpp
    ${MH_RECAST_SOURCES}
)

# Jolt is built without RTTI. This class inherits JPH::DebugRendererSimple, so
# its vtable must not reference that typeinfo.
set_source_files_properties(
    ${MH_ENGINE_DIR}/Engine/src/Physics/JoltDebugRenderer.cpp
    PROPERTIES COMPILE_OPTIONS "-fno-rtti")

# What every engine source is compiled with, whichever target it goes into.
set(MH_ENGINE_INCLUDES
    "${MH_ENGINE_DIR}/Engine/include"
    "${MH_ENGINE_DIR}/Engine/src"
    "${MH_ENGINE_DIR}/Engine/third_party/stb"
    "${MH_ENGINE_DIR}/Engine/third_party/dr_libs"
    "${MH_ENGINE_DIR}/Engine/third_party/pl_mpeg"
    "${RECAST_SRC}/Recast/Include"
    "${RECAST_SRC}/Detour/Include"
    "${MH_ENGINE_DIR}/build/_deps/json-src/include"
)
set(MH_WEB_PORT_FLAGS
    "SHELL:--use-port=emdawnwebgpu"
    "SHELL:--use-port=freetype"
    "SHELL:--use-port=harfbuzz"
)
