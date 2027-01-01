# Turns on the warnings of the engine for <target>. They are PRIVATE, so they don't apply to targets that link it.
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
        )
    endif()
endfunction()

# vulkyrie_add_library(<lib> ALIAS <Name>
#                      [PUBLIC_DEPS <target>...] [PRIVATE_DEPS <target>...]
#                      [EXTRA_MODULES <file>...] [EXTRA_BASE_DIRS <dir>...])
#
# Builds the static library vulkyrie_<lib> with the alias Vulkyrie::<Name> from all .cpp and .cppm files in the calling
# folder and its subfolders. All libraries except core link Vulkyrie::Core, which has the definitions that the whole
# engine needs.
function(vulkyrie_add_library lib)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "ALIAS" "PUBLIC_DEPS;PRIVATE_DEPS;EXTRA_MODULES;EXTRA_BASE_DIRS")

    if(NOT ARG_ALIAS OR ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "vulkyrie_add_library(${lib}): needs ALIAS <Name>; unknown arguments: ${ARG_UNPARSED_ARGUMENTS}")
    endif()

    set(target vulkyrie_${lib})

    file(GLOB_RECURSE sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)
    file(GLOB_RECURSE modules CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cppm)

    add_library(${target} STATIC ${sources})
    add_library(Vulkyrie::${ARG_ALIAS} ALIAS ${target})
    target_compile_features(${target} PUBLIC cxx_std_26)

    target_sources(${target}
        PUBLIC
            FILE_SET CXX_MODULES
            BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR} ${ARG_EXTRA_BASE_DIRS}
            FILES ${modules} ${ARG_EXTRA_MODULES}
    )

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
