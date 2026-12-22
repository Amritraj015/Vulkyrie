# -------------------------------------
# Global configuration
# -------------------------------------
cmake_minimum_required(VERSION 4.2)

# CMake 4.3's ID for its experimental `import std;` gate. The ID can change between CMake releases: if configure
# says `import std` support isn't enabled, set it to that release's (`Help/dev/experimental.rst` in CMake's source).
set(CMAKE_EXPERIMENTAL_CXX_IMPORT_STD "451f2fe2-a8a2-47c3-bc32-94786d8fc91b")

project(vulkyrie VERSION 0.0.1)
set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_MODULE_STD ON)

# -------------------------------------
# Options
# -------------------------------------
option(VULKYRIE_BUILD_EXAMPLES "Build Vulkyrie examples" ON)
option(VULKYRIE_BUILD_CLI "Build vulky-cli" ON)
option(VULKYRIE_BUILD_EDITOR "Build Vulkyrie Editor" ON)
option(VULKYRIE_BUILD_TESTS "Build Vulkyrie tests" ON)
option(VULKYRIE_BUILD_BENCHMARKS "Build Vulkyrie benchmarks" OFF)
option(VULKYRIE_EXPORT_COMPILE_COMMANDS "Export compile_commands.json" ON)

# -------------------------------------
# Export compile commands
# -------------------------------------
set(CMAKE_EXPORT_COMPILE_COMMANDS ${VULKYRIE_EXPORT_COMPILE_COMMANDS})

if(VULKYRIE_EXPORT_COMPILE_COMMANDS)
    add_custom_target(export-compile-commands ALL
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_BINARY_DIR}/compile_commands.json"
            "${CMAKE_SOURCE_DIR}/compile_commands.json"
        COMMENT "Exporting compile_commands.json to source directory"
    )
endif()

# -------------------------------------
# Include dependencies configuration
# -------------------------------------
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/cmake")
include(Dependencies)
include(VulkyrieLibrary)

# -------------------------------------
# Build the Vulkyrie Engine.
# -------------------------------------
add_subdirectory(engine)

# -------------------------------------
# Build the Vulkyrie CLI tool.
# -------------------------------------
if(VULKYRIE_BUILD_CLI)
    add_subdirectory(vulky-cli)
endif()

# -------------------------------------
# Examples/Games based on the Vulkyrie engine
# -------------------------------------
if(VULKYRIE_BUILD_EXAMPLES)
    add_subdirectory(examples/sandbox)
endif()

# -------------------------------------
# Build Editor 
# -------------------------------------
if(VULKYRIE_BUILD_EDITOR)
    add_subdirectory(editor)
endif()

# -------------------------------------
# Build tests
# -------------------------------------
if(VULKYRIE_BUILD_TESTS)
    add_subdirectory(tests)
endif()

# -------------------------------------
# Build benchmarks
# -------------------------------------
# Off by default: benchmarks only mean anything in a Release build, so paying for them in every
# Debug configure would be pure friction. The `benchmarks-*` and `all-*` presets turn them on.
if(VULKYRIE_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()
