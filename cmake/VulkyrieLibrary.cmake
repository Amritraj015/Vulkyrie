# Applies the engine's warning flags to <target>, PRIVATE so its consumers keep their own.
function(vulkyrie_set_warnings target)
    if(MSVC)
        target_compile_options(${target} PRIVATE /W4 /WX)
    else()
        target_compile_options(${target}
            PRIVATE
                -Wall
                -Wextra
                -Wconversion
                -Wsign-conversion
                -Wpedantic
                -Werror
                # CMake recompiles each module interface for every importing target and passes Clang an unused -c.
                $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-unused-command-line-argument>
        )
    endif()
endfunction()

# vulkyrie_add_library(<lib> ALIAS <Name>
#                      [PUBLIC_DEPS <target>...] [PRIVATE_DEPS <target>...]
#                      [EXTRA_MODULES <file>...] [EXTRA_BASE_DIRS <dir>...])
#
# Builds the static library vulkyrie_<lib>, aliased Vulkyrie::<Name>, from every .cpp and .cppm under the calling
# folder. Modules under its internal/ folder are private: no other target can import them, nor can its own public
# modules. Every library but core links Vulkyrie::Core, which carries the engine-wide definitions.
function(vulkyrie_add_library lib)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "ALIAS" "PUBLIC_DEPS;PRIVATE_DEPS;EXTRA_MODULES;EXTRA_BASE_DIRS")

    if(NOT ARG_ALIAS OR ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "vulkyrie_add_library(${lib}): needs ALIAS <Name>; unknown arguments: ${ARG_UNPARSED_ARGUMENTS}")
    endif()

    set(target vulkyrie_${lib})

    file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
    file(GLOB_RECURSE public_modules CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cppm)
    file(GLOB_RECURSE internal_modules CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/internal/*.cppm)

    if(internal_modules)
        list(REMOVE_ITEM public_modules ${internal_modules})
    endif()

    list(APPEND public_modules ${ARG_EXTRA_MODULES})

    add_library(${target} STATIC ${sources})
    add_library(Vulkyrie::${ARG_ALIAS} ALIAS ${target})
    target_compile_features(${target} PUBLIC cxx_std_26)

    # Each set only when non-empty: CMake builds a library's modules again for its importers, and generation fails
    # when that copy has no sources.
    if(public_modules)
        target_sources(${target}
            PUBLIC
                FILE_SET CXX_MODULES
                BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} ${ARG_EXTRA_BASE_DIRS}
                FILES ${public_modules}
        )
    endif()

    if(internal_modules)
        target_sources(${target}
            PRIVATE
                FILE_SET ${target}_internal
                TYPE CXX_MODULES
                BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}
                FILES ${internal_modules}
        )
    endif()

    vulkyrie_set_warnings(${target})

    if(NOT lib STREQUAL "core")
        target_link_libraries(${target} PUBLIC Vulkyrie::Core)
    endif()

    if(ARG_PUBLIC_DEPS)
        target_link_libraries(${target} PUBLIC ${ARG_PUBLIC_DEPS})
    endif()

    if(ARG_PRIVATE_DEPS)
        target_link_libraries(${target} PRIVATE ${ARG_PRIVATE_DEPS})
    endif()
endfunction()
