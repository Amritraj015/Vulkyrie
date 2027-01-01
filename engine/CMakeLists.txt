# ---------------------------
# Libraries. Each one comes after the libraries that it imports (docs/architecture.md).
# ---------------------------
add_subdirectory(core)
add_subdirectory(memory)
add_subdirectory(jobs)
add_subdirectory(ecs)
add_subdirectory(platform)
add_subdirectory(rhi)
add_subdirectory(renderer)
add_subdirectory(vulkan)
add_subdirectory(physics)
add_subdirectory(audio)
add_subdirectory(networking)
add_subdirectory(scene)
add_subdirectory(application)
add_subdirectory(main)

# ---------------------------
# Umbrella modules (engine/*.cppm), for apps and tests
# ---------------------------
# No engine library links this target, so the code of the engine can't import an umbrella module.
file(GLOB VULKYRIE_UMBRELLA_MODULES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cppm)

add_library(vulkyrie_engine STATIC)
add_library(Vulkyrie::Engine ALIAS vulkyrie_engine)
target_compile_features(vulkyrie_engine PUBLIC cxx_std_26)

target_sources(vulkyrie_engine
    PUBLIC
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES ${VULKYRIE_UMBRELLA_MODULES}
)

target_link_libraries(vulkyrie_engine
    PUBLIC
        Vulkyrie::Core
        Vulkyrie::Memory
        Vulkyrie::Jobs
        Vulkyrie::ECS
        Vulkyrie::Platform
        Vulkyrie::RHI
        Vulkyrie::Renderer
        Vulkyrie::Physics
        Vulkyrie::Audio
        Vulkyrie::Networking
        Vulkyrie::Scene
        Vulkyrie::Application
)

vulkyrie_set_warnings(vulkyrie_engine)
