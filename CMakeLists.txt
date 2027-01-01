# -------------------------------------
# Global configuration
# -------------------------------------
cmake_minimum_required(VERSION 4.5)

project(vulkyrie VERSION 0.0.1)
set(CMAKE_CXX_STANDARD 26)

# -------------------------------------
# Options
# -------------------------------------
option(VULKYRIE_BUILD_EXAMPLES "Build Vulkyrie examples" ON)
option(VULKYRIE_BUILD_CLI "Build vulky-cli" ON)
option(VULKYRIE_BUILD_EDITOR "Build Vulkyrie Editor" ON)
option(VULKYRIE_BUILD_TESTS "Build Vulkyrie tests" ON)
option(VULKYRIE_BUILD_BENCHMARKS "Build Vulkyrie benchmarks" OFF)
option(VULKYRIE_EXPORT_COMPILE_COMMANDS "Export compile_commands.json" ON)
option(VULKYRIE_UNOPTIMIZED_SHADERS "Compile shaders without optimization, to step through them" OFF)
option(VE_PROFILING "Build the profiler into the engine" ON)

# The presets use the same values: all messages in Debug, and only errors in the other configurations.
set(VE_LOG_LEVEL "$<IF:$<CONFIG:Debug>,5,1>" CACHE STRING "Most detailed log messages to build in: 1 errors, 2 warnings, 3 info, 4 debug, 5 trace")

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
include(Shaders)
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
# Modules shared by the tests and the benchmarks
# -------------------------------------
if(VULKYRIE_BUILD_TESTS OR VULKYRIE_BUILD_BENCHMARKS)
    add_subdirectory(tests/support)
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
# This option is off by default, because the results of a Debug build say nothing about the speed of the engine.
# The `benchmarks-*` and `all-*` presets turn it on.
if(VULKYRIE_BUILD_BENCHMARKS)
    add_subdirectory(benchmarks)
endif()
