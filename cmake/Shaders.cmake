# Checks the compiled shaders. Optional: the Vulkan SDK has it, vcpkg's Slang doesn't.
find_program(VULKYRIE_SPIRV_VAL spirv-val)

# vulkyrie_add_shaders(<target> SOURCES <file.slang>...)
#
# Compiles each file, with all its entry points, to shaders/<name>.spv beside <target>'s binary. Editing a file that a
# shader imports recompiles it too, and a shader that doesn't compile stops the build.
function(vulkyrie_add_shaders target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "" "SOURCES")

    if(NOT ARG_SOURCES OR ARG_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "vulkyrie_add_shaders(${target}): needs SOURCES <file.slang>...; unknown arguments: ${ARG_UNPARSED_ARGUMENTS}")
    endif()

    set(outputs "")

    foreach(source IN LISTS ARG_SOURCES)
        cmake_path(ABSOLUTE_PATH source)
        cmake_path(GET source STEM LAST_ONLY name)
        cmake_path(GET source PARENT_PATH shader_include_dir)
        set(output ${CMAKE_CURRENT_BINARY_DIR}/shaders/${name}.spv)

        set(validate "")
        if(VULKYRIE_SPIRV_VAL)
            set(validate COMMAND ${VULKYRIE_SPIRV_VAL} --target-env vulkan1.3 --scalar-block-layout ${output})
        endif()

        # COMMAND_EXPAND_LISTS drops the empty argument that `$<CONFIG:Debug>` leaves in Release, which crashes slangc.
        add_custom_command(
            OUTPUT ${output}
            BYPRODUCTS ${output}.json
            COMMAND slang::slangc ${source}
                    -target spirv -profile spirv_1_6
                    -fvk-use-entrypoint-name -fvk-use-scalar-layout -matrix-layout-column-major
                    -DVE_TARGET_SPIRV
                    -I ${shader_include_dir}
                    -depfile ${output}.d -reflection-json ${output}.json
                    $<$<CONFIG:Debug>:-g> $<IF:$<BOOL:${VULKYRIE_UNOPTIMIZED_SHADERS}>,-O0,-O2>
                    -o ${output}
            ${validate}
            DEPENDS ${source}
            DEPFILE ${output}.d
            COMMENT "Compiling shader ${name}"
            COMMAND_EXPAND_LISTS
            VERBATIM
        )

        list(APPEND outputs ${output})
    endforeach()

    add_custom_target(${target}_shaders DEPENDS ${outputs})
    set_target_properties(${target}_shaders PROPERTIES VULKYRIE_SHADERS "${outputs}")
endfunction()

# vulkyrie_copy_shaders(<app>)
#
# Copies the engine's compiled shaders to assets/shaders/ beside <app>'s binary, where the engine looks for them.
function(vulkyrie_copy_shaders app)
    get_target_property(shaders vulkyrie_renderer_shaders VULKYRIE_SHADERS)
    set(copies "")

    # Not a POST_BUILD step of <app>: that runs only when <app> is linked, so editing a shader would change nothing.
    foreach(shader IN LISTS shaders)
        cmake_path(GET shader FILENAME name)
        set(copy ${CMAKE_CURRENT_BINARY_DIR}/assets/shaders/${name})

        add_custom_command(
            OUTPUT ${copy}
            COMMAND ${CMAKE_COMMAND} -E copy ${shader} ${copy}
            DEPENDS ${shader}
            COMMENT "Copying shader ${name} for ${app}"
            VERBATIM
        )

        list(APPEND copies ${copy})
    endforeach()

    add_custom_target(${app}_shaders DEPENDS ${copies})
    add_dependencies(${app}_shaders vulkyrie_renderer_shaders)
    add_dependencies(${app} ${app}_shaders)
endfunction()
