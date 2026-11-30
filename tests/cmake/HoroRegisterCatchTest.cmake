include_guard(GLOBAL)

function(horo_register_catch_test target)
    cmake_parse_arguments(PARSE_ARGV 1 ARG "" "WINDOWS_FOCUSED_OWNER" "LABELS;EXTRA_ARGS;PROPERTIES;TEST_SPEC")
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
endfunction()
