# spirv-val checks the compiled shaders. It is optional, because it is part of the Vulkan SDK but not of vcpkg's Slang.
find_program(VULKYRIE_SPIRV_VAL spirv-val)

# vulkyrie_add_shaders(<target> SOURCES <file.slang>...)
#
# Compiles each file with all its entry points to shaders/<name>.spv in the build folder of <target>. A shader is also
# compiled again after a change to a file that it imports. An error in a shader stops the build.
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

        # In Release, `$<CONFIG:Debug>` leaves an empty argument, which crashes slangc. COMMAND_EXPAND_LISTS removes it.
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
# Copies the compiled shaders of the engine to assets/shaders/ in the build folder of <app>, where the engine looks for
# them.
function(vulkyrie_copy_shaders app)
    get_target_property(shaders vulkyrie_renderer_shaders VULKYRIE_SHADERS)
    set(copies "")

    # This can't be a POST_BUILD step of <app>. Such a step only runs when <app> is linked, so a changed shader alone
    # wouldn't be copied.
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
