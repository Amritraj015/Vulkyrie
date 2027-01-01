# The modules that both `tests` and `benchmarks` import. They are built once as a library that both link. One of them is
# the mock backend, the only complete implementation of the RendererBackend concept besides the Vulkan one.
file(GLOB_RECURSE VULKYRIE_TEST_SUPPORT_MODULES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cppm)

add_library(vulkyrie_test_support STATIC)
target_compile_features(vulkyrie_test_support PUBLIC cxx_std_26)

target_sources(vulkyrie_test_support
    PUBLIC
        FILE_SET CXX_MODULES
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
        FILES ${VULKYRIE_TEST_SUPPORT_MODULES}
)

target_link_libraries(vulkyrie_test_support PUBLIC
    Vulkyrie::Core
    Vulkyrie::RHI
)
