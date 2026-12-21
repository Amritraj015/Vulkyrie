set(VULKYRIE_PRELUDE_HEADER ${CMAKE_CURRENT_LIST_DIR}/engine/include/vulkyrie_prelude.h)

# Precompiles the prelude into every plain file of `target`. Call it after the target's last target_sources().
# Module files can't take a precompiled header, so these skip it: every file in the target's module file sets, and
# every .cpp that holds a module declaration. That scan runs at configure time: a .cpp converted to a module file
# needs a re-configure (`cmake --preset ...`), or it compiles with the prelude and fails.
function(vulkyrie_use_prelude target)
    get_target_property(source_dir ${target} SOURCE_DIR)
    get_target_property(sources ${target} SOURCES)

    set(module_files "")

    foreach(source IN LISTS sources)
        cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${source_dir}" OUTPUT_VARIABLE path)
        file(STRINGS "${path}" declaration LIMIT_COUNT 1 REGEX "^(export[ \t]+)?module[ \t;]")

        if(declaration)
            list(APPEND module_files "${path}")
        endif()
    endforeach()

    get_target_property(module_sets ${target} CXX_MODULE_SETS)

    foreach(module_set IN LISTS module_sets)
        if(module_set STREQUAL "CXX_MODULES")
            get_target_property(files ${target} CXX_MODULE_SET)
        else()
            get_target_property(files ${target} CXX_MODULE_SET_${module_set})
        endif()

        if(files)
            list(APPEND module_files ${files})
        endif()
    endforeach()

    if(module_files)
        set_source_files_properties(${module_files} TARGET_DIRECTORY ${target} PROPERTIES SKIP_PRECOMPILE_HEADERS ON)
    endif()

    target_precompile_headers(${target} PRIVATE ${VULKYRIE_PRELUDE_HEADER})
endfunction()
