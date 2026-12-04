include_guard(GLOBAL)

function(horo_register_catch_test target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "LINUX_FOCUSED" "WINDOWS_FOCUSED_OWNER;LINUX_ISOLATED_PROFILE"
        "LABELS;EXTRA_ARGS;PROPERTIES;TEST_SPEC;LINUX_FOCUSED_SOURCES")
    set(test_specification)
    if(ARG_TEST_SPEC)
        list(APPEND test_specification TEST_SPEC ${ARG_TEST_SPEC})
    endif()
    horo_ci_catch_labels(${target})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_compile_definitions(${target} PRIVATE HORO_PROJECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
    target_link_libraries(${target} PRIVATE Catch2::Catch2WithMain)
    catch_discover_tests(${target}
            TEST_PREFIX "${target}::"
            ${test_specification}
            EXTRA_ARGS ${ARG_EXTRA_ARGS}
    )
    horo_ci_catch_properties(${target})
    if(ARG_WINDOWS_FOCUSED_OWNER)
        horo_register_windows_focused_test(${target} ${ARG_WINDOWS_FOCUSED_OWNER})
    endif()
    if("LINUX_FOCUSED_SOURCES" IN_LIST ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "LINUX_FOCUSED_SOURCES requires a source list for ${target}")
    endif()
    if(ARG_LINUX_FOCUSED OR ARG_LINUX_FOCUSED_SOURCES)
        horo_register_linux_focused_test(${target} ${ARG_LINUX_FOCUSED_SOURCES})
        if(ARG_LINUX_ISOLATED_PROFILE)
            set_property(GLOBAL APPEND_STRING PROPERTY HORO_CI_LINUX_ISOLATED_TESTS
                "${target}\t${ARG_LINUX_ISOLATED_PROFILE}\n")
        endif()
    elseif(ARG_LINUX_ISOLATED_PROFILE)
        message(FATAL_ERROR "Linux isolated profile for ${target} requires focused source registration")
    endif()
    if("LINUX_ISOLATED_PROFILE" IN_LIST ARG_KEYWORDS_MISSING_VALUES)
        message(FATAL_ERROR "LINUX_ISOLATED_PROFILE requires a profile name for ${target}")
    endif()
endfunction()
