find_package(Vulkan REQUIRED)

# What the engine links for Vulkan. macOS changes it below.
set(MH_VULKAN_TARGET Vulkan::Vulkan)
if (APPLE)
    # macOS has no Vulkan of its own. The loader that was found (Homebrew's or the Vulkan SDK's)
    # says it lives at the path it was installed to, and a game linked to it as it is would only
    # start on a machine with that same install. So the engine links a copy that says
    # @rpath/libvulkan.1.dylib, and the copy travels beside the programs. MoltenVK, the driver
    # the loader opens (Vulkan over Metal), is kept with it for Build Game to put in a game.
    set(MH_VULKAN_RUNTIME_DIR "${CMAKE_BINARY_DIR}/mh-vulkan" CACHE INTERNAL "The Vulkan loader and MoltenVK a game carries")
    file(MAKE_DIRECTORY "${MH_VULKAN_RUNTIME_DIR}")
    get_filename_component(_mh_vk_real "${Vulkan_LIBRARY}" REALPATH)
    get_filename_component(_mh_vk_dir "${Vulkan_LIBRARY}" DIRECTORY)
    set(_mh_vk_copy "${MH_VULKAN_RUNTIME_DIR}/libvulkan.1.dylib")
    if (NOT EXISTS "${_mh_vk_copy}" OR "${_mh_vk_real}" IS_NEWER_THAN "${_mh_vk_copy}")
        execute_process(COMMAND ${CMAKE_COMMAND} -E copy "${_mh_vk_real}" "${_mh_vk_copy}")
        execute_process(COMMAND chmod u+w "${_mh_vk_copy}")
        execute_process(COMMAND install_name_tool -id "@rpath/libvulkan.1.dylib" "${_mh_vk_copy}" ERROR_QUIET)
        # Changing the name breaks the signature the file had, and an Apple Silicon Mac does not
        # load a library whose signature is broken: it is signed again, to no one ("ad hoc").
        execute_process(COMMAND codesign --force --sign - "${_mh_vk_copy}" ERROR_QUIET RESULT_VARIABLE _mh_vk_signed)
        if (NOT _mh_vk_signed EQUAL 0)
            message(WARNING "codesign could not sign ${_mh_vk_copy}; the programs may not start")
        endif()
    endif()
    find_library(MH_MOLTENVK_LIBRARY NAMES MoltenVK HINTS "${_mh_vk_dir}" "$ENV{VULKAN_SDK}/lib")
    if (MH_MOLTENVK_LIBRARY)
        get_filename_component(_mh_mvk_real "${MH_MOLTENVK_LIBRARY}" REALPATH)
        set(_mh_mvk_copy "${MH_VULKAN_RUNTIME_DIR}/libMoltenVK.dylib")
        if (NOT EXISTS "${_mh_mvk_copy}" OR "${_mh_mvk_real}" IS_NEWER_THAN "${_mh_mvk_copy}")
            execute_process(COMMAND ${CMAKE_COMMAND} -E copy "${_mh_mvk_real}" "${_mh_mvk_copy}")
            execute_process(COMMAND chmod u+w "${_mh_mvk_copy}")
        endif()
        # Their licences (both Apache 2.0), when the install has them.
        get_filename_component(_mh_mvk_home "${_mh_mvk_real}/../.." ABSOLUTE)
        get_filename_component(_mh_vk_home "${_mh_vk_real}/../.." ABSOLUTE)
        foreach (_mh_name LICENSE LICENSE.txt)
            if (EXISTS "${_mh_mvk_home}/${_mh_name}")
                configure_file("${_mh_mvk_home}/${_mh_name}" "${MH_VULKAN_RUNTIME_DIR}/LICENSE-MoltenVK.txt" COPYONLY)
            endif()
            if (EXISTS "${_mh_vk_home}/${_mh_name}")
                configure_file("${_mh_vk_home}/${_mh_name}" "${MH_VULKAN_RUNTIME_DIR}/LICENSE-Vulkan-Loader.txt" COPYONLY)
            endif()
        endforeach()
    else()
        message(WARNING "MoltenVK was not found beside the Vulkan loader: a packaged game will not carry it")
    endif()
    add_library(mh_vulkan_loader SHARED IMPORTED GLOBAL)
    set_target_properties(mh_vulkan_loader PROPERTIES
        IMPORTED_LOCATION "${_mh_vk_copy}"
        IMPORTED_SONAME "@rpath/libvulkan.1.dylib"
        INTERFACE_INCLUDE_DIRECTORIES "${Vulkan_INCLUDE_DIRS}"
    )
    set(MH_VULKAN_TARGET mh_vulkan_loader)
endif()

# Copies the Vulkan loader beside a program (macOS only; nothing elsewhere). with_driver also
# copies MoltenVK and the licences: the player's folder is what Build Game packages from.
function(mh_copy_vulkan_runtime target with_driver)
    if (NOT APPLE)
        return()
    endif()
    add_custom_command(TARGET ${target} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_VULKAN_RUNTIME_DIR}/libvulkan.1.dylib" $<TARGET_FILE_DIR:${target}>/libvulkan.1.dylib
        VERBATIM)
    if (with_driver AND EXISTS "${MH_VULKAN_RUNTIME_DIR}/libMoltenVK.dylib")
        add_custom_command(TARGET ${target} POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MH_VULKAN_RUNTIME_DIR}/libMoltenVK.dylib" $<TARGET_FILE_DIR:${target}>/libMoltenVK.dylib
            VERBATIM)
        foreach (_mh_licence LICENSE-MoltenVK.txt LICENSE-Vulkan-Loader.txt)
            if (EXISTS "${MH_VULKAN_RUNTIME_DIR}/${_mh_licence}")
                add_custom_command(TARGET ${target} POST_BUILD
                    COMMAND ${CMAKE_COMMAND} -E copy_if_different
                        "${MH_VULKAN_RUNTIME_DIR}/${_mh_licence}" $<TARGET_FILE_DIR:${target}>/${_mh_licence}
                    VERBATIM)
            endif()
        endforeach()
    endif()
endfunction()
find_program(GLSLANG_VALIDATOR glslangValidator HINTS "$ENV{VULKAN_SDK}/Bin" REQUIRED)

add_library(glad STATIC
    third_party/glad/src/gl.c
)
target_include_directories(glad PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/glad/include
)
set_target_properties(glad PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    FOLDER ThirdParty
)

file(GLOB_RECURSE MH_PUBLIC_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/include/*.h"
)
file(GLOB_RECURSE MH_PRIVATE_HEADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h"
)
file(GLOB_RECURSE MH_SHADERS CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.vert"
    "${CMAKE_CURRENT_SOURCE_DIR}/shaders/*.frag"
)

set(MH_SOURCES
    src/AnimationClip.cpp
    src/Animator.cpp
    src/StateMachine.cpp
    src/Asset.cpp
    src/Audio/Audio.cpp
    src/Audio/AudioStream.cpp
    src/Audio/StbVorbis.cpp
    src/BaseGame.cpp
    src/BehaviourSystem.cpp
    src/BehaviourRegistry.cpp
    src/Camera.cpp
    src/CharacterController.cpp
    src/Collider.cpp
    src/Files.cpp
    src/SaveData.cpp
    src/Joint.cpp
    src/Vehicle.cpp
    src/Ragdoll.cpp
    src/Config.cpp
    src/Lod.cpp
    src/Decal.cpp
    src/EventBus.cpp
    src/FramePass.cpp
    src/GameObject.cpp
    src/GpuBuffer.cpp
    src/GpuTexture.cpp
    src/Hardware.cpp
    src/Jobs.cpp
    src/Cloth.cpp
    src/SoftBody.cpp
    src/SoftBodyShapes.cpp
    src/SpringBones.cpp
    src/TailAnimator.cpp
    src/TailSkin.cpp
    src/Wind.cpp
    src/Import/StbImageImporter.cpp
    src/Import/TextureCodec.cpp
    src/Input.cpp
    src/InputMap.cpp
    src/InputRouter.cpp
    src/SdlGamepads.cpp
    src/Localization.cpp
    src/Video.cpp
    src/VideoPlayer.cpp
    src/CameraScreen.cpp
    src/MeshInstances.cpp
    src/InstanceBatch.cpp
    src/Navigation.cpp
    src/NavMesh.cpp
    src/DungeonBuilder.cpp
    src/CityBuilder.cpp
    src/Destructible.cpp
    src/Fracture.cpp
    src/Rubble.cpp
    src/Cutscene.cpp
    src/Log.cpp
    src/Layer.cpp
    src/Mesh.cpp
    src/Matrix4.cpp
    src/Material.cpp
    src/FaceShade.cpp
    src/Node.cpp
    src/NodeObject.cpp
    src/FogFluid.cpp
    src/LineRenderer.cpp
    src/ReactiveFog.cpp
    src/Swarm.cpp
    src/SwarmRagdoll.cpp
    src/LiquidVolume.cpp
    src/ExpressionRig.cpp
    src/PuppetAsset.cpp
    src/Puppet.cpp
    src/LiquidSurface.cpp
    src/Physics/GroundBake.cpp
    src/Physics/Buoyancy.cpp
    src/AnimCurve.cpp
    src/ParticleEmitter.cpp
    src/Import/EffekseerImport.cpp
    src/Import/VirtualMeshBuild.cpp
    src/VirtualMesh.cpp
    src/VirtualGeometry.cpp
    src/Physics/JoltContext.cpp
    src/Physics/JoltDebugRenderer.cpp
    src/Physics/JoltLayers.cpp
    src/Physics/PhysicsWorld.cpp
    src/Platform.cpp
    src/PostProcess.cpp
    src/VisualStyle.cpp
    src/Program.cpp
    src/Quaternion.cpp
    src/RenderSystem.cpp
    src/Sound.cpp
    src/Sprite.cpp
    src/Tilemap.cpp
    src/Terrain.cpp
    src/Scene.cpp
    src/SkyImage.cpp
    src/SceneManager.cpp
    src/Timer.cpp
    src/Ui/UiAtlas.cpp
    src/Ui/UiButton.cpp
    src/Ui/UiCanvas.cpp
    src/Ui/UiDocument.cpp
    src/Ui/UiFont.cpp
    src/Ui/UiInput.cpp
    src/Ui/UiLabel.cpp
    src/Ui/UiGeometry.cpp
    src/Ui/UiHost.cpp
    src/Ui/UiPanel.cpp
    src/Ui/UiScrollView.cpp
    src/Ui/UiSlider.cpp
    src/Ui/UiSprite.cpp
    src/Ui/UiPuppet.cpp
    src/Ui/UiVideo.cpp
    src/Ui/UiToggle.cpp
    src/Ui/UiTooltip.cpp
    src/Ui/UiTween.cpp
    src/Ui/UiWidget.cpp
    src/Texture.cpp
    src/Window.cpp
    src/Render/GpuLost.cpp
    src/Render/OpenGL/OpenGLDeferredTargets.cpp
    src/Render/OpenGL/OpenGLCompute.cpp
    src/Render/OpenGL/OpenGLGpuBuffer.cpp
    src/Render/OpenGL/OpenGLGpuMeshCache.cpp
    src/Render/OpenGL/OpenGLGpuTexture.cpp
    src/Render/OpenGL/OpenGLProgram.cpp
    src/Render/OpenGL/OpenGLProgramCache.cpp
    src/Render/OpenGL/OpenGLRenderSystem.cpp
    src/Render/MeshDrawPlan.cpp
    src/Render/ShadowMaps.cpp
    src/Render/ShadowAtlas.cpp
    src/Render/TemporalJitter.cpp
    src/Render/Vulkan/VulkanDeferredTargets.cpp
    src/Render/Vulkan/VulkanCompute.cpp
    src/Render/Vulkan/VulkanDescriptors.cpp
    src/Render/Vulkan/VulkanDevice.cpp
    src/Render/Vulkan/VulkanGpuBuffer.cpp
    src/Render/Vulkan/VulkanGpuMeshCache.cpp
    src/Render/Vulkan/VulkanGpuTexture.cpp
    src/Render/Vulkan/VulkanPipelines.cpp
    src/Render/Vulkan/VulkanReactiveFog.cpp
    src/Render/Vulkan/VulkanLiquidSurface.cpp
    src/Render/Vulkan/VulkanVirtualGeometry.cpp
    src/Render/Vulkan/VulkanProgram.cpp
    src/Render/Vulkan/VulkanSwapchain.cpp
    src/Render/Vulkan/VulkanRenderSystem.cpp
)

add_library(MostlyHarmless SHARED
    ${MH_SOURCES}
    ${MH_PUBLIC_HEADERS}
    ${MH_PRIVATE_HEADERS}
    ${MH_SHADERS}
)

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
    ${MH_SOURCES}
    ${MH_PUBLIC_HEADERS}
    ${MH_PRIVATE_HEADERS}
    ${MH_SHADERS}
)

target_include_directories(MostlyHarmless
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/dr_libs
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/pl_mpeg
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/vma
)

target_compile_definitions(MostlyHarmless
    PRIVATE
        MH_ENGINE_EXPORTS
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
)

if (MSVC)
    target_compile_options(MostlyHarmless PRIVATE /W4 /wd4251 /wd4275 /utf-8)
    # Scene.cpp has more sections than an object file holds without it, in Debug.
    set_source_files_properties(src/Scene.cpp PROPERTIES COMPILE_FLAGS "/bigobj")
endif()

target_link_libraries(MostlyHarmless
    PUBLIC
        SDL2::SDL2
        nlohmann_json::nlohmann_json
    PRIVATE
        glad
        OpenAL::OpenAL
        Jolt
        MHRecast
        ${MH_VULKAN_TARGET}
        freetype
        harfbuzz
        meshoptimizer
)

if (WIN32)
    target_link_libraries(MostlyHarmless PRIVATE opengl32)
else()
    find_package(Threads REQUIRED)
    target_link_libraries(MostlyHarmless PRIVATE Threads::Threads ${CMAKE_DL_LIBS})
endif()

if (NOT MSVC)
    # Jolt is built without RTTI. This class inherits JPH::DebugRendererSimple, so its vtable
    # must not reference that typeinfo (the same as Web/engine.cmake).
    set_source_files_properties(src/Physics/JoltDebugRenderer.cpp PROPERTIES COMPILE_OPTIONS "-fno-rtti")
endif()
if (APPLE)
    # macOS: a source without RTTI that can still throw (std::vector's length_error) carries its
    # own private copy of std::exception's typeinfo, and the linker gives that copy to the whole
    # library. Types are told apart by address there, so every catch (std::exception&) in the
    # engine would miss an exception thrown from another module. This source throws nothing of
    # its own, so it is built without exceptions and the copy is never made.
    set_source_files_properties(src/Physics/JoltDebugRenderer.cpp PROPERTIES COMPILE_OPTIONS "-fno-rtti;-fno-exceptions")
endif()

set_target_properties(MostlyHarmless PROPERTIES
    OUTPUT_NAME MostlyHarmless
    FOLDER Engine
)
mh_copy_vulkan_runtime(MostlyHarmless OFF)

set(MH_VK_SHADER_DIR ${CMAKE_CURRENT_SOURCE_DIR}/shaders/vulkan)
set(MH_VK_SPV_DIR ${CMAKE_CURRENT_BINARY_DIR}/shaders/vulkan CACHE INTERNAL "Compiled SPIR-V output")
file(MAKE_DIRECTORY ${MH_VK_SPV_DIR})

set(MH_SPV_FILES)
foreach(shader gbuffer.vert gbuffer.frag gbuffer_disney.vert gbuffer_disney.frag gbuffer_cutout.vert gbuffer_cutout.frag gbuffer_disney_cutout.vert gbuffer_disney_cutout.frag gbuffer_terrain.vert gbuffer_terrain.frag gbuffer_terrain_disney.vert gbuffer_terrain_disney.frag gbuffer_terrain_toon.vert gbuffer_terrain_toon.frag gbuffer_terrain_comic.vert gbuffer_terrain_comic.frag gbuffer_terrain_comic_nonormal.vert gbuffer_terrain_comic_nonormal.frag gbuffer_terrain_watercolor.vert gbuffer_terrain_watercolor.frag gbuffer_toon.vert gbuffer_toon.frag gbuffer_comic.vert gbuffer_comic.frag gbuffer_comic_nonormal.vert gbuffer_comic_nonormal.frag gbuffer_toon_cutout.vert gbuffer_toon_cutout.frag gbuffer_comic_cutout.vert gbuffer_comic_cutout.frag gbuffer_comic_nonormal_cutout.vert gbuffer_comic_nonormal_cutout.frag gbuffer_watercolor.vert gbuffer_watercolor.frag gbuffer_watercolor_cutout.vert gbuffer_watercolor_cutout.frag gbuffer_debug.vert gbuffer_debug.frag deferred_light.vert deferred_light.frag lighting_disney.frag lighting_toon.frag lighting_soft_toon.frag lighting_comic.frag lighting_watercolor.frag transparent.vert transparent.frag particle.vert particle.frag particle_multiply.vert particle_multiply.frag sprite_fx.vert sprite_fx.frag water.vert water.frag reactive_fog.vert reactive_fog.frag reactive_fog_column.frag particle_distortion.vert particle_distortion.frag particle_distortion_additive.vert particle_distortion_additive.frag tonemap.vert tonemap.frag smaa.frag temporal.frag taa_resolve.frag taa_present.frag motion.vert motion.frag motion_hull.vert motion_hull.frag motion_blur.frag depth_of_field.frag exposure_meter.frag bloom_prefilter.vert bloom_prefilter.frag bloom_downsample.vert bloom_downsample.frag bloom_upsample.vert bloom_upsample.frag bloom_combine.vert bloom_combine.frag shadow.vert shadow.frag shadow_cutout.vert shadow_cutout.frag shadow_point.frag depth_prepass.vert depth_prepass.frag occlusion_box.vert occlusion_box.frag shadow_mask.vert shadow_mask.frag screen_occlusion.frag contact_shadow.frag ui.vert ui.frag light_volume.vert light_volume.frag light_mark.vert light_mark.frag light_restore.vert light_restore.frag depth_resolve.frag decal.vert decal.frag decal_normal.vert decal_normal.frag half_minmax.vert half_minmax.frag half_scene.vert half_scene.frag half_composite.vert half_composite.frag particle_half.vert particle_half.frag transparent_half.vert transparent_half.frag particle_distortion_half.vert particle_distortion_half.frag particle_distortion_additive_half.vert particle_distortion_additive_half.frag indirect_screen.vert indirect_screen.frag indirect_trace.vert indirect_trace.frag indirect_apply.vert indirect_apply.frag reflection_screen.vert reflection_screen.frag distance_fog.frag light_shafts.frag light_shafts_apply.frag skin_scatter.vert skin_scatter.frag overdraw.vert overdraw.frag overdraw_view.frag fresnel.vert fresnel.frag ghost.vert ghost.frag dissolve_edge.vert dissolve_edge.frag highlight.vert highlight.frag outline_hull.vert outline_hull.frag outline_mask.vert outline_mask.frag outline_ring.frag triangle.vert triangle.frag sample.vert sample.frag gbuffer_cube.vert gbuffer_cube.frag liquid_surface.frag liquid_shadow.frag virtual_resolve.frag virtual_hw.vert virtual_hw.frag virtual_motion.frag virtual_hw_motion.vert virtual_hw_motion.frag virtual_overlay.vert virtual_overlay.frag)
    add_custom_command(
        OUTPUT ${MH_VK_SPV_DIR}/${shader}.spv
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders" ${MH_VK_SHADER_DIR}/${shader} -o ${MH_VK_SPV_DIR}/${shader}.spv
        DEPENDS ${MH_VK_SHADER_DIR}/${shader} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_surface.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_surface_body.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_density.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_shadow.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_shadow_body.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/instance.inc.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_coverage.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_bounce.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/probe_grid.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/reflection_fallback.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/reflection_trace.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/screen_bounce.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/indirect_gi.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/indirect_filter.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/skin_scatter.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/gt_tonemap.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_surface.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/water_surface.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/exposure_meter.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/grade_lut.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/smaa_blend.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/temporal_resolve.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/taa_resolve.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_uv.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_prev_skin.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_blur.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/lod_dither.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sprite_fx.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/ui_fx.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shadow.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shadow_vulkan.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/tangent_normal.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/screen_occlusion.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/contact_shadow.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/terrain_blend.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/soft_toon.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/watercolor.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/watercolor_paper.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/watercolor_surface.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_hull.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/depth_of_field.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/vignette.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog_frame_vulkan.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shafts.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shafts_upsample.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/comic_style.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_types.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_fetch.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_pack.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_resolve_body.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_hw_body.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_surface_body.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_overlay_body.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_motion_body.glsl
        COMMENT "Compiling ${shader} to SPIR-V"
    )
    list(APPEND MH_SPV_FILES ${MH_VK_SPV_DIR}/${shader}.spv)
endforeach()

# Compute programs (GpuCompute.h): written once here, built to SPIR-V for Vulkan and, from
# that, to each other backend's form. Add a new one to this list, and a new include it
# takes to MH_COMPUTE_INCLUDES.
set(MH_COMPUTE_SHADERS compute_test.comp instance_clip.comp rubble_spawn.comp rubble_step.comp swarm_clear.comp swarm_grid.comp swarm_step.comp swarm_draw.comp swarm_spawn.comp swarm_probe.comp swarm_hit.comp swarm_report.comp swarm_doll_start.comp swarm_doll_step.comp swarm_doll_draw.comp liquid_clear.comp liquid_p2g.comp liquid_force.comp liquid_grid.comp liquid_g2p.comp liquid_emit.comp liquid_present.comp liquid_report.comp liquid_column.comp surface_step.comp surface_report.comp virtual_clear.comp virtual_walk.comp virtual_cull.comp virtual_raster.comp virtual_pyramid.comp)
set(MH_COMPUTE_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rubble_common.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/swarm_common.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/swarm_ragdoll.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_common.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/surface_common.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_types.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_params.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_fetch.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_pyramid.glsl ${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_cull_body.glsl)
foreach(shader ${MH_COMPUTE_SHADERS})
    add_custom_command(
        OUTPUT ${MH_VK_SPV_DIR}/${shader}.spv
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders" ${MH_VK_SHADER_DIR}/${shader} -o ${MH_VK_SPV_DIR}/${shader}.spv
        DEPENDS ${MH_VK_SHADER_DIR}/${shader} ${MH_COMPUTE_INCLUDES}
        COMMENT "Compiling ${shader} to SPIR-V"
    )
    list(APPEND MH_SPV_FILES ${MH_VK_SPV_DIR}/${shader}.spv)
endforeach()

add_custom_target(MostlyHarmlessSpirv DEPENDS ${MH_SPV_FILES})
set_target_properties(MostlyHarmlessSpirv PROPERTIES FOLDER Engine)
add_dependencies(MostlyHarmless MostlyHarmlessSpirv)

add_executable(EngineTests
    tests/EngineTests.cpp
)
target_link_libraries(EngineTests PRIVATE MostlyHarmless)
target_include_directories(EngineTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_compile_definitions(EngineTests PRIVATE MH_TEST_DATA_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/data")
if (MSVC)
    # /bigobj: the tests are one file, with more sections in a Debug build than an object
    # file otherwise holds.
    target_compile_options(EngineTests PRIVATE /W4 /wd4251 /wd4275 /utf-8 /bigobj)
endif()
set_target_properties(EngineTests PROPERTIES FOLDER Engine)
add_test(NAME EngineTests COMMAND EngineTests)

# Linux: Dawn's package for Ubuntu, of the same release as the Windows one below, in its own
# library too (libMostlyHarmlessWebGpu.so) so nothing else links Dawn.
if (UNIX AND NOT APPLE)
    option(MH_WEBGPU "Build the WebGPU renderer. The first configure downloads Dawn's package (36 MB)." ON)
endif()
if (UNIX AND NOT APPLE AND MH_WEBGPU)
    set(MH_DAWN_REV "67d4d6e64b0755d638f76549794692badfdbc8ab")
    set(MH_DAWN_URL "https://github.com/google/dawn/releases/download/v20261016.190333/Dawn-${MH_DAWN_REV}-ubuntu-latest-Release.tar.gz")
    include(FetchContent)
    FetchContent_Declare(
        dawn_release
        URL "${MH_DAWN_URL}"
        URL_HASH SHA256=20ff88448def9645ceeff30911e07295aeb433be23e26180c96019b4300bff5a
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(dawn_release)
    if (NOT dawn_release_POPULATED)
        FetchContent_Populate(dawn_release)
    endif()
    set(MH_DAWN_ROOT "${dawn_release_SOURCE_DIR}")
    set(MH_DAWN_LIB "")
    foreach (MH_DAWN_CANDIDATE lib/libwebgpu_dawn.a lib64/libwebgpu_dawn.a lib/libwebgpu_dawn.so lib64/libwebgpu_dawn.so)
        if (NOT MH_DAWN_LIB AND EXISTS "${MH_DAWN_ROOT}/${MH_DAWN_CANDIDATE}")
            set(MH_DAWN_LIB "${MH_DAWN_ROOT}/${MH_DAWN_CANDIDATE}")
        endif()
    endforeach()
    if (NOT MH_DAWN_LIB)
        message(FATAL_ERROR "Dawn library missing under ${MH_DAWN_ROOT}")
    endif()

    add_library(mh_dawn UNKNOWN IMPORTED GLOBAL)
    set_target_properties(mh_dawn PROPERTIES
        IMPORTED_LOCATION "${MH_DAWN_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${MH_DAWN_ROOT}/include"
    )

    add_library(MostlyHarmlessWebGpu SHARED
        src/Render/WebGpu/WebGpuRenderSystem.cpp
        src/Render/WebGpu/WebGpuLinuxWindow.cpp
    )
    set_target_properties(MostlyHarmlessWebGpu PROPERTIES
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        OUTPUT_NAME MostlyHarmlessWebGpu
    )
    target_include_directories(MostlyHarmlessWebGpu PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(MostlyHarmlessWebGpu PRIVATE
        mh_dawn
        MostlyHarmless
        SDL2::SDL2
        Threads::Threads
        ${CMAKE_DL_LIBS}
    )
endif()

# macOS on Apple Silicon: Dawn's package for macOS, of the same release, in its own library
# (libMostlyHarmlessWebGpu.dylib). Dawn draws through Metal there. An Intel Mac has another
# package (macos-15-intel) that this does not fetch: WebGPU is left out on it.
#
# Off unless asked for, because two things are still missing on a Mac:
#  - Dawn's C++ header needs a newer compiler than Xcode 13's (clang 16 or later).
#  - The tint in Dawn's macOS package is built without its SPIR-V reader, and the shaders
#    below are turned from SPIR-V to WGSL with it. They need a tint that reads SPIR-V.
if (APPLE AND MH_CPU_IS_ARM)
    option(MH_WEBGPU "Build the WebGPU renderer (not working on macOS yet). The first configure downloads Dawn's package (14 MB)." OFF)
endif()
if (APPLE AND MH_CPU_IS_ARM AND MH_WEBGPU)
    set(MH_DAWN_REV "67d4d6e64b0755d638f76549794692badfdbc8ab")
    set(MH_DAWN_URL "https://github.com/google/dawn/releases/download/v20261016.190333/Dawn-${MH_DAWN_REV}-macos-latest-Release.tar.gz")
    include(FetchContent)
    FetchContent_Declare(
        dawn_release
        URL "${MH_DAWN_URL}"
        URL_HASH SHA256=736fccba78b8a2fde8bfd55d045e890933b0a01776aed5a29b9f024735404193
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(dawn_release)
    if (NOT dawn_release_POPULATED)
        FetchContent_Populate(dawn_release)
    endif()
    set(MH_DAWN_ROOT "${dawn_release_SOURCE_DIR}")
    set(MH_DAWN_LIB "")
    foreach (MH_DAWN_CANDIDATE lib/libwebgpu_dawn.a lib/libwebgpu_dawn.dylib)
        if (NOT MH_DAWN_LIB AND EXISTS "${MH_DAWN_ROOT}/${MH_DAWN_CANDIDATE}")
            set(MH_DAWN_LIB "${MH_DAWN_ROOT}/${MH_DAWN_CANDIDATE}")
        endif()
    endforeach()
    if (NOT MH_DAWN_LIB)
        message(FATAL_ERROR "Dawn library missing under ${MH_DAWN_ROOT}")
    endif()

    add_library(mh_dawn UNKNOWN IMPORTED GLOBAL)
    set_target_properties(mh_dawn PROPERTIES
        IMPORTED_LOCATION "${MH_DAWN_LIB}"
        INTERFACE_INCLUDE_DIRECTORIES "${MH_DAWN_ROOT}/include"
    )

    add_library(MostlyHarmlessWebGpu SHARED
        src/Render/WebGpu/WebGpuRenderSystem.cpp
    )
    set_target_properties(MostlyHarmlessWebGpu PROPERTIES
        FOLDER Engine
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        OUTPUT_NAME MostlyHarmlessWebGpu
    )
    target_include_directories(MostlyHarmlessWebGpu PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_link_libraries(MostlyHarmlessWebGpu PRIVATE
        mh_dawn
        MostlyHarmless
        SDL2::SDL2
        "-framework Metal"
        "-framework QuartzCore"
        "-framework IOKit"
        "-framework IOSurface"
        "-framework Foundation"
        "-framework Cocoa"
        "-framework CoreGraphics"
    )
    target_compile_definitions(EngineTests PRIVATE MH_TEST_WEBGPU)
endif()

# Dawn's Windows package is one Release static library. It lives in its own DLL
# so MostlyHarmless, the editor, and the game do not link it. The DLL uses the
# release CRT so it matches that library. createRenderSystem loads it by name.
if (WIN32)
    set(MH_DAWN_REV "67d4d6e64b0755d638f76549794692badfdbc8ab")
    set(MH_DAWN_URL "https://github.com/google/dawn/releases/download/v20261016.190333/Dawn-${MH_DAWN_REV}-windows-latest-Release.tar.gz")
    include(FetchContent)
    FetchContent_Declare(
        dawn_release
        URL "${MH_DAWN_URL}"
        URL_HASH SHA256=57402c6aa887e30d3e5710707d6b0677d8292538ab941628c624635022bfa49f
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    )
    FetchContent_GetProperties(dawn_release)
    if (NOT dawn_release_POPULATED)
        FetchContent_Populate(dawn_release)
    endif()
    # CMake extracts this tarball at the source dir root (include/ and lib/),
    # with no nested Dawn-<rev>-windows-latest-Release folder.
    set(MH_DAWN_ROOT "${dawn_release_SOURCE_DIR}")
    if (NOT EXISTS "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib")
        message(FATAL_ERROR "Dawn static library missing at ${MH_DAWN_ROOT}/lib/webgpu_dawn.lib")
    endif()
    # A truncated extract makes link.exe report LNK1127, library is corrupt.
    # Re-extract the archive from the tarball. Do not rewrite it with lib.exe.
    if (NOT CMAKE_AR)
        message(FATAL_ERROR "lib.exe is required to repair webgpu_dawn.lib")
    endif()
    execute_process(
        COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File
            "${CMAKE_CURRENT_SOURCE_DIR}/cmake/trim_dawn_lib.ps1"
            "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib"
            "${CMAKE_AR}"
        RESULT_VARIABLE MH_DAWN_TRIM
    )
    if (NOT MH_DAWN_TRIM EQUAL 0)
        message(FATAL_ERROR "Could not repair webgpu_dawn.lib")
    endif()

    add_library(mh_dawn STATIC IMPORTED GLOBAL)
    set_target_properties(mh_dawn PROPERTIES
        IMPORTED_LOCATION "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib"
        IMPORTED_LOCATION_DEBUG "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib"
        IMPORTED_LOCATION_RELEASE "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib"
        IMPORTED_LOCATION_RELWITHDEBINFO "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib"
        IMPORTED_LOCATION_MINSIZEREL "${MH_DAWN_ROOT}/lib/webgpu_dawn.lib"
        INTERFACE_INCLUDE_DIRECTORIES "${MH_DAWN_ROOT}/include"
    )

    add_library(MostlyHarmlessWebGpu SHARED
        src/Render/WebGpu/WebGpuRenderSystem.cpp
    )
    set_target_properties(MostlyHarmlessWebGpu PROPERTIES
        FOLDER Engine
        CXX_STANDARD 20
        CXX_STANDARD_REQUIRED ON
        MSVC_RUNTIME_LIBRARY "MultiThreadedDLL"
        OUTPUT_NAME MostlyHarmlessWebGpu
    )
    target_include_directories(MostlyHarmlessWebGpu PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/include
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )
    target_compile_definitions(MostlyHarmlessWebGpu PRIVATE
        _ITERATOR_DEBUG_LEVEL=0
        NDEBUG
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )
    if (MSVC)
        target_compile_options(MostlyHarmlessWebGpu PRIVATE /W4 /wd4251 /wd4275 /utf-8 /U_DEBUG /MD)
    endif()
    target_link_libraries(MostlyHarmlessWebGpu PRIVATE
        mh_dawn
        MostlyHarmless
        SDL2::SDL2
        user32
        onecore_apiset
        dxguid
    )
endif()

if (TARGET MostlyHarmlessWebGpu)
    add_dependencies(EngineTests MostlyHarmlessWebGpu)

    # Vertex WGSL negates clip Y once. Fragment WGSL is the Vulkan SPIR-V path
    # run through tint. --invert-y on this glslang leaves GLSL SPIR-V unchanged.
    if (WIN32)
        set(MH_TINT "${MH_DAWN_ROOT}/bin/tint.exe")
    else()
        set(MH_TINT "${MH_DAWN_ROOT}/bin/tint")
    endif()
    if (NOT EXISTS "${MH_TINT}")
        message(FATAL_ERROR "Dawn tint missing at ${MH_TINT}")
    endif()
    set(MH_WGSL_DIR "${CMAKE_CURRENT_BINARY_DIR}/shaders/webgpu")
    set(MH_WEBGPU_VERTEX_SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/webgpu_vertex.cmake")
    file(MAKE_DIRECTORY "${MH_WGSL_DIR}")
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/triangle.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/triangle.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/triangle.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/triangle.webgpu.vert" -o "${MH_WGSL_DIR}/triangle.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/triangle.vert.wgsl"
            "${MH_WGSL_DIR}/triangle.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/triangle.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling triangle.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/triangle.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/triangle.frag" -o "${MH_WGSL_DIR}/triangle.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/triangle.frag.wgsl"
            "${MH_WGSL_DIR}/triangle.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/triangle.frag"
        COMMENT "Compiling triangle.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/sample.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/sample.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/sample.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/sample.webgpu.vert" -o "${MH_WGSL_DIR}/sample.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/sample.vert.wgsl"
            "${MH_WGSL_DIR}/sample.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/sample.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling sample.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/sample.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/sample.frag" -o "${MH_WGSL_DIR}/sample.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/sample.frag.wgsl"
            "${MH_WGSL_DIR}/sample.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/sample.frag"
        COMMENT "Compiling sample.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_cube.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_cube.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_cube.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_cube.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_cube.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_cube.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_cube.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_cube.vert" "${MH_WEBGPU_VERTEX_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl"
        COMMENT "Compiling gbuffer_cube.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_cube.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/gbuffer_cube.frag" -o "${MH_WGSL_DIR}/gbuffer_cube.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_cube.frag.wgsl"
            "${MH_WGSL_DIR}/gbuffer_cube.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_cube.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/watercolor_surface.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/tangent_normal.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/lod_dither.glsl"
        COMMENT "Compiling gbuffer_cube.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_debug.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_debug.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_debug.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_debug.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_debug.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_debug.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_debug.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_debug.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling gbuffer_debug.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_debug_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/gbuffer_debug_view.frag" -o "${MH_WGSL_DIR}/gbuffer_debug_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_debug_view.frag.wgsl"
            "${MH_WGSL_DIR}/gbuffer_debug_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_debug_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
        COMMENT "Compiling gbuffer_debug_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/deferred_light.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/deferred_light.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/deferred_light.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/deferred_light.webgpu.vert" -o "${MH_WGSL_DIR}/deferred_light.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/deferred_light.vert.wgsl"
            "${MH_WGSL_DIR}/deferred_light.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/deferred_light.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling deferred_light.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/deferred_light_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/deferred_light_view.frag" -o "${MH_WGSL_DIR}/deferred_light_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/deferred_light_view.frag.wgsl"
            "${MH_WGSL_DIR}/deferred_light_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/deferred_light_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
        COMMENT "Compiling deferred_light_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/lighting_toon_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/lighting_toon_view.frag" -o "${MH_WGSL_DIR}/lighting_toon_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/lighting_toon_view.frag.wgsl"
            "${MH_WGSL_DIR}/lighting_toon_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/lighting_toon_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
        COMMENT "Compiling lighting_toon_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/lighting_soft_toon_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/lighting_soft_toon_view.frag" -o "${MH_WGSL_DIR}/lighting_soft_toon_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/lighting_soft_toon_view.frag.wgsl"
            "${MH_WGSL_DIR}/lighting_soft_toon_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/lighting_soft_toon_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/soft_toon.glsl"
        COMMENT "Compiling lighting_soft_toon_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/depth_of_field_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/depth_of_field_view.frag" -o "${MH_WGSL_DIR}/depth_of_field_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/depth_of_field_view.frag.wgsl"
            "${MH_WGSL_DIR}/depth_of_field_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/depth_of_field_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/depth_of_field.glsl"
        COMMENT "Compiling depth_of_field_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/lighting_comic_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/lighting_comic_view.frag" -o "${MH_WGSL_DIR}/lighting_comic_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/lighting_comic_view.frag.wgsl"
            "${MH_WGSL_DIR}/lighting_comic_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/lighting_comic_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/comic_style.glsl"
        COMMENT "Compiling lighting_comic_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/lighting_disney_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/lighting_disney_view.frag" -o "${MH_WGSL_DIR}/lighting_disney_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/lighting_disney_view.frag.wgsl"
            "${MH_WGSL_DIR}/lighting_disney_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/lighting_disney_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_bounce.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/probe_grid.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/reflection_fallback.glsl"
        COMMENT "Compiling lighting_disney_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/lighting_watercolor_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/lighting_watercolor_view.frag" -o "${MH_WGSL_DIR}/lighting_watercolor_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/lighting_watercolor_view.frag.wgsl"
            "${MH_WGSL_DIR}/lighting_watercolor_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/lighting_watercolor_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/gt_tonemap.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/watercolor.glsl"
        COMMENT "Compiling lighting_watercolor_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/shadow_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/shadow_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/shadow_view.webgpu.vert" -o "${MH_WGSL_DIR}/shadow_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_view.vert.wgsl"
            "${MH_WGSL_DIR}/shadow_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl"
        COMMENT "Compiling shadow_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/shadow_view.frag" -o "${MH_WGSL_DIR}/shadow_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_view.frag.wgsl"
            "${MH_WGSL_DIR}/shadow_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/lod_dither.glsl"
        COMMENT "Compiling shadow_view.frag to WGSL"
    )
    # The shadow atlas's point-light faces (the distance to the light) and the clear of a tile.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_point_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/shadow_point_view.frag" -o "${MH_WGSL_DIR}/shadow_point_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_point_view.frag.wgsl"
            "${MH_WGSL_DIR}/shadow_point_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_point_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/lod_dither.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl"
        COMMENT "Compiling shadow_point_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_clear_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/shadow_clear_view.frag" -o "${MH_WGSL_DIR}/shadow_clear_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_clear_view.frag.wgsl"
            "${MH_WGSL_DIR}/shadow_clear_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_clear_view.frag"
        COMMENT "Compiling shadow_clear_view.frag to WGSL"
    )
    # The clipped casters of the shadow atlas: cutouts and masked faces.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_clip_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/shadow_clip_view.frag" -o "${MH_WGSL_DIR}/shadow_clip_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_clip_view.frag.wgsl"
            "${MH_WGSL_DIR}/shadow_clip_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_clip_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/lod_dither.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl"
        COMMENT "Compiling shadow_clip_view.frag to WGSL"
    )
    # Occlusion culling: the box of a mesh against the scene's depth, with the G-buffer's flip.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/occlusion_box_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/occlusion_box_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/occlusion_box_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/occlusion_box_view.webgpu.vert" -o "${MH_WGSL_DIR}/occlusion_box_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/occlusion_box_view.vert.wgsl"
            "${MH_WGSL_DIR}/occlusion_box_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/occlusion_box_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling occlusion_box_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/occlusion_box_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/occlusion_box_view.frag" -o "${MH_WGSL_DIR}/occlusion_box_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/occlusion_box_view.frag.wgsl"
            "${MH_WGSL_DIR}/occlusion_box_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/occlusion_box_view.frag"
        COMMENT "Compiling occlusion_box_view.frag to WGSL"
    )
    # Virtualized geometry (VirtualGeometry.h): the clusters the rasterizer draws, and the
    # pass that makes pixels of those drawn in compute.
    foreach(shader virtual_hw_view virtual_hw_motion_view virtual_overlay_view)
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${shader}.vert.wgsl"
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE=${MH_VK_SHADER_DIR}/${shader}.vert"
                "-DOUTPUT=${MH_WGSL_DIR}/${shader}.webgpu.vert"
                -P "${MH_WEBGPU_VERTEX_SCRIPT}"
            COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
                "${MH_WGSL_DIR}/${shader}.webgpu.vert" -o "${MH_WGSL_DIR}/${shader}.vert.spv"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${shader}.vert.wgsl"
                "${MH_WGSL_DIR}/${shader}.vert.spv"
            DEPENDS "${MH_VK_SHADER_DIR}/${shader}.vert" "${MH_WEBGPU_VERTEX_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_types.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_fetch.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_pack.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_resolve_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_hw_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_surface_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_motion_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_overlay_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_uv.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/tangent_normal.glsl"
            COMMENT "Compiling ${shader}.vert to WGSL"
        )
    endforeach()
    foreach(shader virtual_hw_view.frag virtual_resolve_view.frag virtual_motion_view.frag virtual_hw_motion.frag virtual_overlay.frag)
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${shader}.wgsl"
            COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
                "${MH_VK_SHADER_DIR}/${shader}" -o "${MH_WGSL_DIR}/${shader}.spv"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${shader}.wgsl"
                "${MH_WGSL_DIR}/${shader}.spv"
            DEPENDS "${MH_VK_SHADER_DIR}/${shader}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_types.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_fetch.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_pack.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_resolve_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_hw_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_surface_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_motion_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/virtual_overlay_body.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_uv.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/tangent_normal.glsl"
            COMMENT "Compiling ${shader} to WGSL"
        )
    endforeach()
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/tonemap_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/tonemap_view.frag" -o "${MH_WGSL_DIR}/tonemap_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/tonemap_view.frag.wgsl"
            "${MH_WGSL_DIR}/tonemap_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/tonemap_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/gt_tonemap.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/grade_lut.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/vignette.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/watercolor_paper.glsl"
        COMMENT "Compiling tonemap_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/smaa_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/smaa_view.frag" -o "${MH_WGSL_DIR}/smaa_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/smaa_view.frag.wgsl"
            "${MH_WGSL_DIR}/smaa_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/smaa_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/smaa_blend.glsl"
        COMMENT "Compiling smaa_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/screen_masks_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/screen_masks_view.frag" -o "${MH_WGSL_DIR}/screen_masks_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/screen_masks_view.frag.wgsl"
            "${MH_WGSL_DIR}/screen_masks_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/screen_masks_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/screen_occlusion.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/contact_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
        COMMENT "Compiling screen_masks_view.frag to WGSL"
    )
    # Disney's passes after its light (disneyAfterLight): the skin scatter, the indirect
    # light, the screen reflection, and the distance fog the Disney light pass leaves out.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/skin_scatter_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/skin_scatter_view.frag" -o "${MH_WGSL_DIR}/skin_scatter_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/skin_scatter_view.frag.wgsl"
            "${MH_WGSL_DIR}/skin_scatter_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/skin_scatter_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skin_scatter.glsl"
        COMMENT "Compiling skin_scatter_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/indirect_trace_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/indirect_trace_view.frag" -o "${MH_WGSL_DIR}/indirect_trace_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/indirect_trace_view.frag.wgsl"
            "${MH_WGSL_DIR}/indirect_trace_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/indirect_trace_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/indirect_gi.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
        COMMENT "Compiling indirect_trace_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/indirect_apply_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/indirect_apply_view.frag" -o "${MH_WGSL_DIR}/indirect_apply_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/indirect_apply_view.frag.wgsl"
            "${MH_WGSL_DIR}/indirect_apply_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/indirect_apply_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/indirect_filter.glsl"
        COMMENT "Compiling indirect_apply_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/reflection_screen_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/reflection_screen_view.frag" -o "${MH_WGSL_DIR}/reflection_screen_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/reflection_screen_view.frag.wgsl"
            "${MH_WGSL_DIR}/reflection_screen_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/reflection_screen_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/reflection_fallback.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/reflection_trace.glsl"
        COMMENT "Compiling reflection_screen_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/liquid_surface_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/liquid_surface_view.frag" -o "${MH_WGSL_DIR}/liquid_surface_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/liquid_surface_view.frag.wgsl"
            "${MH_WGSL_DIR}/liquid_surface_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/liquid_surface_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_surface.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_surface_body.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_density.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
        COMMENT "Compiling liquid_surface_view.frag to WGSL"
    )
    # The shadow a granular liquid casts: Vulkan's own file, read here as it is.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/liquid_shadow_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/liquid_shadow.frag" -o "${MH_WGSL_DIR}/liquid_shadow_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/liquid_shadow_view.frag.wgsl"
            "${MH_WGSL_DIR}/liquid_shadow_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/liquid_shadow.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_shadow.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_shadow_body.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/liquid_density.glsl"
        COMMENT "Compiling liquid_shadow.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/distance_fog_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/distance_fog_view.frag" -o "${MH_WGSL_DIR}/distance_fog_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/distance_fog_view.frag.wgsl"
            "${MH_WGSL_DIR}/distance_fog_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/distance_fog_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
        COMMENT "Compiling distance_fog_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/light_shafts_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/light_shafts_view.frag" -o "${MH_WGSL_DIR}/light_shafts_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/light_shafts_view.frag.wgsl"
            "${MH_WGSL_DIR}/light_shafts_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/light_shafts_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shafts.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shafts_upsample.glsl"
        COMMENT "Compiling light_shafts_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/light_shafts_apply_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/light_shafts_apply_view.frag" -o "${MH_WGSL_DIR}/light_shafts_apply_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/light_shafts_apply_view.frag.wgsl"
            "${MH_WGSL_DIR}/light_shafts_apply_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/light_shafts_apply_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shafts.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_shafts_upsample.glsl"
        COMMENT "Compiling light_shafts_apply_view.frag to WGSL"
    )
    # Half-resolution particles (halfResPass): the depths' range and the half picture under
    # them, the three half draws on the sprite vertex stage, and the composite.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/half_minmax_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/half_minmax_view.frag" -o "${MH_WGSL_DIR}/half_minmax_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/half_minmax_view.frag.wgsl"
            "${MH_WGSL_DIR}/half_minmax_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/half_minmax_view.frag"
        COMMENT "Compiling half_minmax_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/half_scene_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/half_scene_view.frag" -o "${MH_WGSL_DIR}/half_scene_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/half_scene_view.frag.wgsl"
            "${MH_WGSL_DIR}/half_scene_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/half_scene_view.frag"
        COMMENT "Compiling half_scene_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/half_composite_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/half_composite_view.frag" -o "${MH_WGSL_DIR}/half_composite_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/half_composite_view.frag.wgsl"
            "${MH_WGSL_DIR}/half_composite_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/half_composite_view.frag"
        COMMENT "Compiling half_composite_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/particle_half_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/particle_half_view.frag" -o "${MH_WGSL_DIR}/particle_half_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/particle_half_view.frag.wgsl"
            "${MH_WGSL_DIR}/particle_half_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/particle_half_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_surface.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_view.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_coverage.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/gt_tonemap.glsl"
        COMMENT "Compiling particle_half_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/transparent_half_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/transparent_half_view.frag" -o "${MH_WGSL_DIR}/transparent_half_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/transparent_half_view.frag.wgsl"
            "${MH_WGSL_DIR}/transparent_half_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/transparent_half_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_view.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_coverage.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
        COMMENT "Compiling transparent_half_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/particle_distortion_half_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/particle_distortion_half_view.frag" -o "${MH_WGSL_DIR}/particle_distortion_half_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/particle_distortion_half_view.frag.wgsl"
            "${MH_WGSL_DIR}/particle_distortion_half_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/particle_distortion_half_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_view.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/half_coverage.glsl"
        COMMENT "Compiling particle_distortion_half_view.frag to WGSL"
    )
    # WebGPU's motion vectors and temporal resolves (temporal anti-aliasing, the one-frame
    # resolve after SMAA). motion.frag has no bindings and serves as it is.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/motion_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/motion_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/motion_view.webgpu.vert" -o "${MH_WGSL_DIR}/motion_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion_view.vert.wgsl"
            "${MH_WGSL_DIR}/motion_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling motion_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion_skin_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/motion_skin_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/motion_skin_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/motion_skin_view.webgpu.vert" -o "${MH_WGSL_DIR}/motion_skin_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion_skin_view.vert.wgsl"
            "${MH_WGSL_DIR}/motion_skin_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion_skin_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_prev_skin.glsl"
        COMMENT "Compiling motion_skin_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/motion.frag" -o "${MH_WGSL_DIR}/motion.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion.frag.wgsl"
            "${MH_WGSL_DIR}/motion.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_uv.glsl"
        COMMENT "Compiling motion.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/temporal_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/temporal_view.frag" -o "${MH_WGSL_DIR}/temporal_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/temporal_view.frag.wgsl"
            "${MH_WGSL_DIR}/temporal_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/temporal_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/temporal_resolve.glsl"
        COMMENT "Compiling temporal_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/taa_resolve_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/taa_resolve_view.frag" -o "${MH_WGSL_DIR}/taa_resolve_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/taa_resolve_view.frag.wgsl"
            "${MH_WGSL_DIR}/taa_resolve_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/taa_resolve_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/temporal_resolve.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/taa_resolve.glsl"
        COMMENT "Compiling taa_resolve_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/taa_present_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/taa_present_view.frag" -o "${MH_WGSL_DIR}/taa_present_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/taa_present_view.frag.wgsl"
            "${MH_WGSL_DIR}/taa_present_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/taa_present_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/temporal_resolve.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/taa_resolve.glsl"
        COMMENT "Compiling taa_present_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion_blur_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/motion_blur_view.frag" -o "${MH_WGSL_DIR}/motion_blur_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion_blur_view.frag.wgsl"
            "${MH_WGSL_DIR}/motion_blur_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion_blur_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_blur.glsl"
        COMMENT "Compiling motion_blur_view.frag to WGSL"
    )
    # The ink line's motion: its vertex stages, as the line's depth, without
    # webgpu_vertex.cmake's flip of Y, so their Vulkan clip lands in the G-buffer's rows.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion_hull_view.vert.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/motion_hull_view.vert" -o "${MH_WGSL_DIR}/motion_hull_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion_hull_view.vert.wgsl"
            "${MH_WGSL_DIR}/motion_hull_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion_hull_view.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_hull.glsl"
        COMMENT "Compiling motion_hull_view.vert to WGSL for the line's motion"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion_hull_skin_view.vert.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/motion_hull_skin_view.vert" -o "${MH_WGSL_DIR}/motion_hull_skin_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion_hull_skin_view.vert.wgsl"
            "${MH_WGSL_DIR}/motion_hull_skin_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion_hull_skin_view.vert" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_hull.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_prev_skin.glsl"
        COMMENT "Compiling motion_hull_skin_view.vert to WGSL for the line's motion"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/motion_hull_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/motion_hull_view.frag" -o "${MH_WGSL_DIR}/motion_hull_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/motion_hull_view.frag.wgsl"
            "${MH_WGSL_DIR}/motion_hull_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/motion_hull_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/motion_uv.glsl"
        COMMENT "Compiling motion_hull_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/transparent_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/transparent_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/transparent_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/transparent_view.webgpu.vert" -o "${MH_WGSL_DIR}/transparent_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/transparent_view.vert.wgsl"
            "${MH_WGSL_DIR}/transparent_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/transparent_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
        COMMENT "Compiling transparent_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/transparent_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/transparent_view.frag" -o "${MH_WGSL_DIR}/transparent_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/transparent_view.frag.wgsl"
            "${MH_WGSL_DIR}/transparent_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/transparent_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl"
        COMMENT "Compiling transparent_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/sprite_fx_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/sprite_fx_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/sprite_fx_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/sprite_fx_view.webgpu.vert" -o "${MH_WGSL_DIR}/sprite_fx_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/sprite_fx_view.vert.wgsl"
            "${MH_WGSL_DIR}/sprite_fx_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/sprite_fx_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
        COMMENT "Compiling sprite_fx_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/sprite_fx_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/sprite_fx_view.frag" -o "${MH_WGSL_DIR}/sprite_fx_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/sprite_fx_view.frag.wgsl"
            "${MH_WGSL_DIR}/sprite_fx_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/sprite_fx_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sprite_fx.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/gt_tonemap.glsl"
        COMMENT "Compiling sprite_fx_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/particle_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/particle_view.frag" -o "${MH_WGSL_DIR}/particle_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/particle_view.frag.wgsl"
            "${MH_WGSL_DIR}/particle_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/particle_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/particle_surface.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/gt_tonemap.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
        COMMENT "Compiling particle_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/particle_distortion_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/particle_distortion_view.frag" -o "${MH_WGSL_DIR}/particle_distortion_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/particle_distortion_view.frag.wgsl"
            "${MH_WGSL_DIR}/particle_distortion_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/particle_distortion_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl"
        COMMENT "Compiling particle_distortion_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/particle_multiply_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/particle_multiply_view.frag" -o "${MH_WGSL_DIR}/particle_multiply_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/particle_multiply_view.frag.wgsl"
            "${MH_WGSL_DIR}/particle_multiply_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/particle_multiply_view.frag" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
        COMMENT "Compiling particle_multiply_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/effect_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/effect_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/effect_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/effect_view.webgpu.vert" -o "${MH_WGSL_DIR}/effect_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/effect_view.vert.wgsl"
            "${MH_WGSL_DIR}/effect_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/effect_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
        COMMENT "Compiling effect_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/outline_hull_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/outline_hull_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/outline_hull_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/outline_hull_view.webgpu.vert" -o "${MH_WGSL_DIR}/outline_hull_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/outline_hull_view.vert.wgsl"
            "${MH_WGSL_DIR}/outline_hull_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/outline_hull_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_hull.glsl"
        COMMENT "Compiling outline_hull_view.vert to WGSL"
    )
    foreach(MH_SKIN_FX_VERT effect_skin_view transparent_skin_view outline_hull_skin_view)
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${MH_SKIN_FX_VERT}.vert.wgsl"
            COMMAND ${CMAKE_COMMAND}
                "-DSOURCE=${MH_VK_SHADER_DIR}/${MH_SKIN_FX_VERT}.vert"
                "-DOUTPUT=${MH_WGSL_DIR}/${MH_SKIN_FX_VERT}.webgpu.vert"
                -P "${MH_WEBGPU_VERTEX_SCRIPT}"
            COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
                "${MH_WGSL_DIR}/${MH_SKIN_FX_VERT}.webgpu.vert" -o "${MH_WGSL_DIR}/${MH_SKIN_FX_VERT}.vert.spv"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${MH_SKIN_FX_VERT}.vert.wgsl"
                "${MH_WGSL_DIR}/${MH_SKIN_FX_VERT}.vert.spv"
            DEPENDS "${MH_VK_SHADER_DIR}/${MH_SKIN_FX_VERT}.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_hull.glsl"
            COMMENT "Compiling ${MH_SKIN_FX_VERT}.vert to WGSL"
        )
    endforeach()
    # The ink line's depth for the G-buffer's depth colour (outline_hull_depth_view.frag):
    # the line's own vertex stages compiled without webgpu_vertex.cmake's flip of Y. Its
    # vulkanClip matrix then lands in the G-buffer's rows, which that flip and the screen
    # matrix give the geometry.
    foreach(MH_HULL_DEPTH_VERT outline_hull_view outline_hull_skin_view)
        string(REPLACE "outline_hull" "outline_hull_depth" MH_HULL_DEPTH_NAME "${MH_HULL_DEPTH_VERT}")
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${MH_HULL_DEPTH_NAME}.vert.wgsl"
            COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
                "${MH_VK_SHADER_DIR}/${MH_HULL_DEPTH_VERT}.vert" -o "${MH_WGSL_DIR}/${MH_HULL_DEPTH_NAME}.vert.spv"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${MH_HULL_DEPTH_NAME}.vert.wgsl"
                "${MH_WGSL_DIR}/${MH_HULL_DEPTH_NAME}.vert.spv"
            DEPENDS "${MH_VK_SHADER_DIR}/${MH_HULL_DEPTH_VERT}.vert"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/outline_hull.glsl"
            COMMENT "Compiling ${MH_HULL_DEPTH_VERT}.vert to WGSL for the line's depth"
        )
    endforeach()
    foreach(MH_EFFECT_FRAG fresnel_view ghost_view dissolve_edge_view outline_mask_view outline_ring_view outline_hull_view outline_hull_depth_view)
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${MH_EFFECT_FRAG}.frag.wgsl"
            COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
                "${MH_VK_SHADER_DIR}/${MH_EFFECT_FRAG}.frag" -o "${MH_WGSL_DIR}/${MH_EFFECT_FRAG}.frag.spv"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${MH_EFFECT_FRAG}.frag.wgsl"
                "${MH_WGSL_DIR}/${MH_EFFECT_FRAG}.frag.spv"
            DEPENDS "${MH_VK_SHADER_DIR}/${MH_EFFECT_FRAG}.frag"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/transparent_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/dissolve.glsl"
            COMMENT "Compiling ${MH_EFFECT_FRAG}.frag to WGSL"
        )
    endforeach()
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/ui_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/ui_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/ui_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/ui_view.webgpu.vert" -o "${MH_WGSL_DIR}/ui_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/ui_view.vert.wgsl"
            "${MH_WGSL_DIR}/ui_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/ui_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ui_block.glsl"
        COMMENT "Compiling ui_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/ui_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/ui_view.frag" -o "${MH_WGSL_DIR}/ui_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/ui_view.frag.wgsl"
            "${MH_WGSL_DIR}/ui_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/ui_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ui_block.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/ui_fx.glsl"
        COMMENT "Compiling ui_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_skin_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_skin_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_skin_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_skin_view.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_skin_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_skin_view.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_skin_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_skin_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl"
        COMMENT "Compiling gbuffer_skin_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_skin_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/shadow_skin_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/shadow_skin_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/shadow_skin_view.webgpu.vert" -o "${MH_WGSL_DIR}/shadow_skin_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_skin_view.vert.wgsl"
            "${MH_WGSL_DIR}/shadow_skin_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_skin_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl"
        COMMENT "Compiling shadow_skin_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/decal_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/decal_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/decal_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/decal_view.webgpu.vert" -o "${MH_WGSL_DIR}/decal_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/decal_view.vert.wgsl"
            "${MH_WGSL_DIR}/decal_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/decal_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling decal_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/decal_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/decal_view.frag" -o "${MH_WGSL_DIR}/decal_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/decal_view.frag.wgsl"
            "${MH_WGSL_DIR}/decal_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/decal_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
        COMMENT "Compiling decal_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/decal_normal_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/decal_normal_view.frag" -o "${MH_WGSL_DIR}/decal_normal_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/decal_normal_view.frag.wgsl"
            "${MH_WGSL_DIR}/decal_normal_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/decal_normal_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/world_from_depth.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/tangent_normal.glsl"
        COMMENT "Compiling decal_normal_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_terrain_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_terrain_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_terrain_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_terrain_view.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_terrain_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_terrain_view.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_terrain_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_terrain_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling gbuffer_terrain_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_terrain_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/gbuffer_terrain_view.frag" -o "${MH_WGSL_DIR}/gbuffer_terrain_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_terrain_view.frag.wgsl"
            "${MH_WGSL_DIR}/gbuffer_terrain_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_terrain_view.frag"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/normal_pack.glsl"
        COMMENT "Compiling gbuffer_terrain_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/bloom_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/bloom_prefilter.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/bloom_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/bloom_view.webgpu.vert" -o "${MH_WGSL_DIR}/bloom_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/bloom_view.vert.wgsl"
            "${MH_WGSL_DIR}/bloom_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/bloom_prefilter.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling bloom_prefilter.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/bloom_prefilter_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/bloom_prefilter_view.frag" -o "${MH_WGSL_DIR}/bloom_prefilter_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/bloom_prefilter_view.frag.wgsl"
            "${MH_WGSL_DIR}/bloom_prefilter_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/bloom_prefilter_view.frag"
        COMMENT "Compiling bloom_prefilter_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/bloom_downsample_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/bloom_downsample_view.frag" -o "${MH_WGSL_DIR}/bloom_downsample_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/bloom_downsample_view.frag.wgsl"
            "${MH_WGSL_DIR}/bloom_downsample_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/bloom_downsample_view.frag"
        COMMENT "Compiling bloom_downsample_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/bloom_upsample_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/bloom_upsample_view.frag" -o "${MH_WGSL_DIR}/bloom_upsample_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/bloom_upsample_view.frag.wgsl"
            "${MH_WGSL_DIR}/bloom_upsample_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/bloom_upsample_view.frag"
        COMMENT "Compiling bloom_upsample_view.frag to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/bloom_combine_view.frag.wgsl"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_VK_SHADER_DIR}/bloom_combine_view.frag" -o "${MH_WGSL_DIR}/bloom_combine_view.frag.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/bloom_combine_view.frag.wgsl"
            "${MH_WGSL_DIR}/bloom_combine_view.frag.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/bloom_combine_view.frag"
        COMMENT "Compiling bloom_combine_view.frag to WGSL"
    )
    # Reactive fog: layers (vertex goes through the WebGPU vertex script), column pass and
    # composite. The fragment passes read the scene frame of scene_light_frame.glsl.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/reactive_fog_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/reactive_fog_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/reactive_fog_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/reactive_fog_view.webgpu.vert" -o "${MH_WGSL_DIR}/reactive_fog_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/reactive_fog_view.vert.wgsl"
            "${MH_WGSL_DIR}/reactive_fog_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/reactive_fog_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMENT "Compiling reactive_fog_view.vert to WGSL"
    )
    foreach(MH_FOG_FRAG reactive_fog_view reactive_fog_column_view reactive_fog_composite_view)
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${MH_FOG_FRAG}.frag.wgsl"
            COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
                "${MH_VK_SHADER_DIR}/${MH_FOG_FRAG}.frag" -o "${MH_WGSL_DIR}/${MH_FOG_FRAG}.frag.spv"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${MH_FOG_FRAG}.frag.wgsl"
                "${MH_WGSL_DIR}/${MH_FOG_FRAG}.frag.spv"
            DEPENDS "${MH_VK_SHADER_DIR}/${MH_FOG_FRAG}.frag"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/scene_light_frame.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/directional_cascade.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/cube_shadow.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky_visibility.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/sky.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/fog.glsl"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_clusters.glsl"
                "${CMAKE_CURRENT_SOURCE_DIR}/shaders/light_vector.glsl"
            COMMENT "Compiling ${MH_FOG_FRAG}.frag to WGSL"
        )
    endforeach()
    # drawMeshInstances: the cube vertex shader with the world matrix read once an instance.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_cube_instanced.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_cube_instanced.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_cube_instanced.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_cube_instanced.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_cube_instanced.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_cube_instanced.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_cube_instanced.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_cube_instanced.vert" "${MH_WEBGPU_VERTEX_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl"
        COMMENT "Compiling gbuffer_cube_instanced.vert to WGSL"
    )
    # WebGPU's batches: the same with the clip matrix read once an instance too.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_cube_batched.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_cube_batched.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_cube_batched.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_cube_batched.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_cube_batched.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_cube_batched.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_cube_batched.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_cube_batched.vert" "${MH_WEBGPU_VERTEX_SCRIPT}" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl"
        COMMENT "Compiling gbuffer_cube_batched.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/gbuffer_skin_instanced.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/gbuffer_skin_instanced.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/gbuffer_skin_instanced.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/gbuffer_skin_instanced.webgpu.vert" -o "${MH_WGSL_DIR}/gbuffer_skin_instanced.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/gbuffer_skin_instanced.vert.wgsl"
            "${MH_WGSL_DIR}/gbuffer_skin_instanced.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/gbuffer_skin_instanced.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/face_shade.glsl"
        COMMENT "Compiling gbuffer_skin_instanced.vert to WGSL"
    )
    # The same runs into the shadow maps.
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_instanced_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/shadow_instanced_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/shadow_instanced_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/shadow_instanced_view.webgpu.vert" -o "${MH_WGSL_DIR}/shadow_instanced_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_instanced_view.vert.wgsl"
            "${MH_WGSL_DIR}/shadow_instanced_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_instanced_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl"
        COMMENT "Compiling shadow_instanced_view.vert to WGSL"
    )
    add_custom_command(
        OUTPUT "${MH_WGSL_DIR}/shadow_skin_instanced_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND}
            "-DSOURCE=${MH_VK_SHADER_DIR}/shadow_skin_instanced_view.vert"
            "-DOUTPUT=${MH_WGSL_DIR}/shadow_skin_instanced_view.webgpu.vert"
            -P "${MH_WEBGPU_VERTEX_SCRIPT}"
        COMMAND ${GLSLANG_VALIDATOR} -V "-I${CMAKE_CURRENT_SOURCE_DIR}/shaders"
            "${MH_WGSL_DIR}/shadow_skin_instanced_view.webgpu.vert" -o "${MH_WGSL_DIR}/shadow_skin_instanced_view.vert.spv"
        COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/shadow_skin_instanced_view.vert.wgsl"
            "${MH_WGSL_DIR}/shadow_skin_instanced_view.vert.spv"
        DEPENDS "${MH_VK_SHADER_DIR}/shadow_skin_instanced_view.vert" "${MH_WEBGPU_VERTEX_SCRIPT}"
            "${CMAKE_CURRENT_SOURCE_DIR}/shaders/shadow_view_block.glsl" "${CMAKE_CURRENT_SOURCE_DIR}/shaders/skinning.inc.glsl"
        COMMENT "Compiling shadow_skin_instanced_view.vert to WGSL"
    )
    # The compute programs (GpuCompute.h), from the SPIR-V the Vulkan build made of them.
    set(MH_COMPUTE_WGSL)
    set(MH_COMPUTE_WGSL_NAMES)
    foreach(shader ${MH_COMPUTE_SHADERS})
        add_custom_command(
            OUTPUT "${MH_WGSL_DIR}/${shader}.wgsl"
            COMMAND ${MH_TINT} --format wgsl --output-name "${MH_WGSL_DIR}/${shader}.wgsl"
                "${MH_VK_SPV_DIR}/${shader}.spv"
            DEPENDS "${MH_VK_SPV_DIR}/${shader}.spv"
            COMMENT "Compiling ${shader} to WGSL"
        )
        list(APPEND MH_COMPUTE_WGSL "${MH_WGSL_DIR}/${shader}.wgsl")
        list(APPEND MH_COMPUTE_WGSL_NAMES "${shader}.wgsl")
    endforeach()
    add_custom_target(MostlyHarmlessWebGpuShaders DEPENDS
        "${MH_WGSL_DIR}/gbuffer_cube_instanced.vert.wgsl"
        "${MH_WGSL_DIR}/gbuffer_cube_batched.vert.wgsl"
        "${MH_WGSL_DIR}/gbuffer_skin_instanced.vert.wgsl"
        "${MH_WGSL_DIR}/shadow_instanced_view.vert.wgsl"
        "${MH_WGSL_DIR}/shadow_skin_instanced_view.vert.wgsl"
        ${MH_COMPUTE_WGSL}
        "${MH_WGSL_DIR}/reactive_fog_view.vert.wgsl"
        "${MH_WGSL_DIR}/reactive_fog_view.frag.wgsl"
        "${MH_WGSL_DIR}/reactive_fog_column_view.frag.wgsl"
        "${MH_WGSL_DIR}/reactive_fog_composite_view.frag.wgsl"
        "${MH_WGSL_DIR}/triangle.vert.wgsl"
        "${MH_WGSL_DIR}/triangle.frag.wgsl"
        "${MH_WGSL_DIR}/sample.vert.wgsl"
        "${MH_WGSL_DIR}/sample.frag.wgsl"
        "${MH_WGSL_DIR}/gbuffer_cube.vert.wgsl"
        "${MH_WGSL_DIR}/gbuffer_cube.frag.wgsl"
        "${MH_WGSL_DIR}/gbuffer_debug.vert.wgsl"
        "${MH_WGSL_DIR}/gbuffer_debug_view.frag.wgsl"
        "${MH_WGSL_DIR}/deferred_light.vert.wgsl"
        "${MH_WGSL_DIR}/deferred_light_view.frag.wgsl"
        "${MH_WGSL_DIR}/lighting_toon_view.frag.wgsl"
        "${MH_WGSL_DIR}/lighting_comic_view.frag.wgsl"
        "${MH_WGSL_DIR}/lighting_disney_view.frag.wgsl"
        "${MH_WGSL_DIR}/lighting_watercolor_view.frag.wgsl"
        "${MH_WGSL_DIR}/shadow_view.vert.wgsl"
        "${MH_WGSL_DIR}/shadow_view.frag.wgsl"
        "${MH_WGSL_DIR}/shadow_point_view.frag.wgsl"
        "${MH_WGSL_DIR}/shadow_clear_view.frag.wgsl"
        "${MH_WGSL_DIR}/shadow_clip_view.frag.wgsl"
        "${MH_WGSL_DIR}/occlusion_box_view.vert.wgsl"
        "${MH_WGSL_DIR}/occlusion_box_view.frag.wgsl"
        "${MH_WGSL_DIR}/virtual_hw_view.vert.wgsl"
        "${MH_WGSL_DIR}/virtual_hw_view.frag.wgsl"
        "${MH_WGSL_DIR}/virtual_resolve_view.frag.wgsl"
        "${MH_WGSL_DIR}/virtual_motion_view.frag.wgsl"
        "${MH_WGSL_DIR}/virtual_hw_motion_view.vert.wgsl"
        "${MH_WGSL_DIR}/virtual_hw_motion.frag.wgsl"
        "${MH_WGSL_DIR}/virtual_overlay_view.vert.wgsl"
        "${MH_WGSL_DIR}/virtual_overlay.frag.wgsl"
        "${MH_WGSL_DIR}/tonemap_view.frag.wgsl"
        "${MH_WGSL_DIR}/smaa_view.frag.wgsl"
        "${MH_WGSL_DIR}/screen_masks_view.frag.wgsl"
        "${MH_WGSL_DIR}/skin_scatter_view.frag.wgsl"
        "${MH_WGSL_DIR}/liquid_surface_view.frag.wgsl"
        "${MH_WGSL_DIR}/liquid_shadow_view.frag.wgsl"
        "${MH_WGSL_DIR}/indirect_trace_view.frag.wgsl"
        "${MH_WGSL_DIR}/indirect_apply_view.frag.wgsl"
        "${MH_WGSL_DIR}/reflection_screen_view.frag.wgsl"
        "${MH_WGSL_DIR}/distance_fog_view.frag.wgsl"
        "${MH_WGSL_DIR}/light_shafts_view.frag.wgsl"
        "${MH_WGSL_DIR}/light_shafts_apply_view.frag.wgsl"
        "${MH_WGSL_DIR}/half_minmax_view.frag.wgsl"
        "${MH_WGSL_DIR}/half_scene_view.frag.wgsl"
        "${MH_WGSL_DIR}/half_composite_view.frag.wgsl"
        "${MH_WGSL_DIR}/particle_half_view.frag.wgsl"
        "${MH_WGSL_DIR}/transparent_half_view.frag.wgsl"
        "${MH_WGSL_DIR}/particle_distortion_half_view.frag.wgsl"
        "${MH_WGSL_DIR}/motion_view.vert.wgsl"
        "${MH_WGSL_DIR}/motion_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/motion.frag.wgsl"
        "${MH_WGSL_DIR}/temporal_view.frag.wgsl"
        "${MH_WGSL_DIR}/taa_resolve_view.frag.wgsl"
        "${MH_WGSL_DIR}/taa_present_view.frag.wgsl"
        "${MH_WGSL_DIR}/motion_blur_view.frag.wgsl"
        "${MH_WGSL_DIR}/motion_hull_view.vert.wgsl"
        "${MH_WGSL_DIR}/motion_hull_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/motion_hull_view.frag.wgsl"
        "${MH_WGSL_DIR}/transparent_view.vert.wgsl"
        "${MH_WGSL_DIR}/transparent_view.frag.wgsl"
        "${MH_WGSL_DIR}/sprite_fx_view.vert.wgsl"
        "${MH_WGSL_DIR}/sprite_fx_view.frag.wgsl"
        "${MH_WGSL_DIR}/particle_view.frag.wgsl"
        "${MH_WGSL_DIR}/particle_distortion_view.frag.wgsl"
        "${MH_WGSL_DIR}/particle_multiply_view.frag.wgsl"
        "${MH_WGSL_DIR}/effect_view.vert.wgsl"
        "${MH_WGSL_DIR}/effect_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/transparent_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/fresnel_view.frag.wgsl"
        "${MH_WGSL_DIR}/ghost_view.frag.wgsl"
        "${MH_WGSL_DIR}/dissolve_edge_view.frag.wgsl"
        "${MH_WGSL_DIR}/outline_mask_view.frag.wgsl"
        "${MH_WGSL_DIR}/outline_ring_view.frag.wgsl"
        "${MH_WGSL_DIR}/outline_hull_view.vert.wgsl"
        "${MH_WGSL_DIR}/outline_hull_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/outline_hull_view.frag.wgsl"
        "${MH_WGSL_DIR}/outline_hull_depth_view.frag.wgsl"
        "${MH_WGSL_DIR}/outline_hull_depth_view.vert.wgsl"
        "${MH_WGSL_DIR}/outline_hull_depth_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/lighting_soft_toon_view.frag.wgsl"
        "${MH_WGSL_DIR}/depth_of_field_view.frag.wgsl"
        "${MH_WGSL_DIR}/ui_view.vert.wgsl"
        "${MH_WGSL_DIR}/ui_view.frag.wgsl"
        "${MH_WGSL_DIR}/gbuffer_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/shadow_skin_view.vert.wgsl"
        "${MH_WGSL_DIR}/decal_view.vert.wgsl"
        "${MH_WGSL_DIR}/decal_view.frag.wgsl"
        "${MH_WGSL_DIR}/decal_normal_view.frag.wgsl"
        "${MH_WGSL_DIR}/gbuffer_terrain_view.vert.wgsl"
        "${MH_WGSL_DIR}/gbuffer_terrain_view.frag.wgsl"
        "${MH_WGSL_DIR}/bloom_view.vert.wgsl"
        "${MH_WGSL_DIR}/bloom_prefilter_view.frag.wgsl"
        "${MH_WGSL_DIR}/bloom_downsample_view.frag.wgsl"
        "${MH_WGSL_DIR}/bloom_upsample_view.frag.wgsl"
        "${MH_WGSL_DIR}/bloom_combine_view.frag.wgsl")
    set_target_properties(MostlyHarmlessWebGpuShaders PROPERTIES FOLDER Engine)
    add_dependencies(MostlyHarmlessWebGpu MostlyHarmlessWebGpuShaders)

    if (WIN32)
    # Dawn loads dxcompiler.dll with a full path beside this DLL and the executable.
    # A bare name returns Windows error 87, so the SDK copies have to sit there.
    set(MH_DXC_BIN "C:/Program Files (x86)/Windows Kits/10/bin/${CMAKE_VS_WINDOWS_TARGET_PLATFORM_VERSION}/x64")
    foreach (MH_DXC_DLL dxcompiler.dll dxil.dll d3dcompiler_47.dll)
        if (NOT EXISTS "${MH_DXC_BIN}/${MH_DXC_DLL}")
            message(FATAL_ERROR "Dawn needs ${MH_DXC_DLL} from the Windows SDK at ${MH_DXC_BIN}")
        endif()
    endforeach()

    # The SDK's libraries, beside the DLL and in the editor's and the player's folders.
    add_custom_command(TARGET MostlyHarmlessWebGpu POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/dxcompiler.dll" "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/dxil.dll" "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/d3dcompiler_47.dll" "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/dxcompiler.dll" "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/dxil.dll" "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/d3dcompiler_47.dll" "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/dxcompiler.dll" "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/dxil.dll" "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_DXC_BIN}/d3dcompiler_47.dll" "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>"
    )
    endif()

    add_custom_command(TARGET MostlyHarmlessWebGpu POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:MostlyHarmlessWebGpu>"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "$<TARGET_FILE:MostlyHarmlessWebGpu>"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>"
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/triangle.vert.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/triangle.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/triangle.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/triangle.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/sample.vert.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/sample.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/sample.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/sample.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_cube.vert.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/gbuffer_cube.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_cube.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/gbuffer_cube.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_debug.vert.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/gbuffer_debug.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_debug_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/gbuffer_debug_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/deferred_light.vert.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/deferred_light.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/deferred_light_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/deferred_light_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/tonemap_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/tonemap_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_toon_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/lighting_toon_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_comic_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/lighting_comic_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_disney_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/lighting_disney_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_watercolor_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/lighting_watercolor_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/shadow_view.vert.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/shadow_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/shadow_view.frag.wgsl"
            "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/shadow_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/triangle.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/triangle.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/triangle.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/triangle.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/sample.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/sample.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/sample.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/sample.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_cube.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/gbuffer_cube.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_cube.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/gbuffer_cube.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_debug.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/gbuffer_debug.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_debug_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/gbuffer_debug_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/deferred_light.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/deferred_light.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/deferred_light_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/deferred_light_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/tonemap_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/tonemap_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_toon_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/lighting_toon_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_comic_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/lighting_comic_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_disney_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/lighting_disney_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_watercolor_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/lighting_watercolor_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/shadow_view.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/shadow_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/shadow_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/shadow_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/triangle.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/triangle.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/triangle.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/triangle.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/sample.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/sample.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/sample.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/sample.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_cube.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/gbuffer_cube.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_cube.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/gbuffer_cube.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_debug.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/gbuffer_debug.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/gbuffer_debug_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/gbuffer_debug_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/deferred_light.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/deferred_light.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/deferred_light_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/deferred_light_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/tonemap_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/tonemap_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_toon_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/lighting_toon_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_comic_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/lighting_comic_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_disney_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/lighting_disney_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/lighting_watercolor_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/lighting_watercolor_view.frag.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/shadow_view.vert.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/shadow_view.vert.wgsl"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${MH_WGSL_DIR}/shadow_view.frag.wgsl"
            "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/shadow_view.frag.wgsl"
    )
    set(MH_WGSL_TRANSPARENT
        reactive_fog_view.vert.wgsl
        reactive_fog_view.frag.wgsl
        reactive_fog_column_view.frag.wgsl
        reactive_fog_composite_view.frag.wgsl
        transparent_view.vert.wgsl
        transparent_view.frag.wgsl
        sprite_fx_view.vert.wgsl
        sprite_fx_view.frag.wgsl
        particle_view.frag.wgsl
        particle_distortion_view.frag.wgsl
        particle_multiply_view.frag.wgsl
        effect_view.vert.wgsl
        effect_skin_view.vert.wgsl
        transparent_skin_view.vert.wgsl
        fresnel_view.frag.wgsl
        ghost_view.frag.wgsl
        dissolve_edge_view.frag.wgsl
        outline_mask_view.frag.wgsl
        outline_ring_view.frag.wgsl
        outline_hull_view.vert.wgsl
        outline_hull_skin_view.vert.wgsl
        outline_hull_view.frag.wgsl
        outline_hull_depth_view.frag.wgsl
        outline_hull_depth_view.vert.wgsl
        outline_hull_depth_skin_view.vert.wgsl
        lighting_soft_toon_view.frag.wgsl
        depth_of_field_view.frag.wgsl
        ui_view.vert.wgsl
        ui_view.frag.wgsl
        gbuffer_skin_view.vert.wgsl
        shadow_skin_view.vert.wgsl
        shadow_point_view.frag.wgsl
        shadow_clear_view.frag.wgsl
        shadow_clip_view.frag.wgsl
        occlusion_box_view.vert.wgsl
        occlusion_box_view.frag.wgsl
        virtual_hw_view.vert.wgsl
        virtual_hw_view.frag.wgsl
        virtual_resolve_view.frag.wgsl
        virtual_motion_view.frag.wgsl
        virtual_hw_motion_view.vert.wgsl
        virtual_hw_motion.frag.wgsl
        virtual_overlay_view.vert.wgsl
        virtual_overlay.frag.wgsl
        decal_view.vert.wgsl
        decal_view.frag.wgsl
        decal_normal_view.frag.wgsl
        gbuffer_terrain_view.vert.wgsl
        gbuffer_terrain_view.frag.wgsl
        bloom_view.vert.wgsl
        bloom_prefilter_view.frag.wgsl
        bloom_downsample_view.frag.wgsl
        bloom_upsample_view.frag.wgsl
        bloom_combine_view.frag.wgsl
        smaa_view.frag.wgsl
        screen_masks_view.frag.wgsl
        skin_scatter_view.frag.wgsl
        liquid_surface_view.frag.wgsl
        liquid_shadow_view.frag.wgsl
        indirect_trace_view.frag.wgsl
        indirect_apply_view.frag.wgsl
        reflection_screen_view.frag.wgsl
        distance_fog_view.frag.wgsl
        light_shafts_view.frag.wgsl
        light_shafts_apply_view.frag.wgsl
        half_minmax_view.frag.wgsl
        half_scene_view.frag.wgsl
        half_composite_view.frag.wgsl
        particle_half_view.frag.wgsl
        transparent_half_view.frag.wgsl
        particle_distortion_half_view.frag.wgsl
        motion_view.vert.wgsl
        motion_skin_view.vert.wgsl
        motion.frag.wgsl
        temporal_view.frag.wgsl
        taa_resolve_view.frag.wgsl
        taa_present_view.frag.wgsl
        motion_blur_view.frag.wgsl
        motion_hull_view.vert.wgsl
        motion_hull_skin_view.vert.wgsl
        motion_hull_view.frag.wgsl
    )
    list(APPEND MH_WGSL_TRANSPARENT gbuffer_cube_instanced.vert.wgsl gbuffer_cube_batched.vert.wgsl gbuffer_skin_instanced.vert.wgsl shadow_instanced_view.vert.wgsl shadow_skin_instanced_view.vert.wgsl ${MH_COMPUTE_WGSL_NAMES})
    set(MH_WGSL_TRANSPARENT_COPIES)
    foreach(MH_WGSL_NAME ${MH_WGSL_TRANSPARENT})
        list(APPEND MH_WGSL_TRANSPARENT_COPIES
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MH_WGSL_DIR}/${MH_WGSL_NAME}"
                "$<TARGET_FILE_DIR:MostlyHarmlessWebGpu>/shaders/webgpu/${MH_WGSL_NAME}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MH_WGSL_DIR}/${MH_WGSL_NAME}"
                "${CMAKE_BINARY_DIR}/bin/Editor/$<CONFIG>/shaders/webgpu/${MH_WGSL_NAME}"
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                "${MH_WGSL_DIR}/${MH_WGSL_NAME}"
                "${CMAKE_BINARY_DIR}/bin/Game/$<CONFIG>/shaders/webgpu/${MH_WGSL_NAME}"
        )
    endforeach()
    add_custom_command(TARGET MostlyHarmlessWebGpu POST_BUILD
        ${MH_WGSL_TRANSPARENT_COPIES}
    )
endif()

