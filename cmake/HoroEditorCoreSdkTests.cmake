include_guard(GLOBAL)

function(horo_add_editor_core_sdk_consumer_test)
    if(NOT BUILD_TESTING OR NOT HORO_INSTALL_EDITOR_CORE_SDK OR CMAKE_CROSSCOMPILING)
        return()
    endif()
    add_test(NAME HoroEditorCoreSdkExternalConsumer
        COMMAND "${CMAKE_COMMAND}"
            "-DHORO_TEST_CONFIG=$<CONFIG>"
            "-DHORO_TEST_SDK_VERSION=${HORO_ENGINE_VERSION}"
            "-DHORO_TEST_ENGINE_BUILD=${CMAKE_BINARY_DIR}"
            "-DHORO_TEST_FIXTURE=${PROJECT_SOURCE_DIR}/tests/cmake/editor_core_sdk_consumer"
            "-DHORO_TEST_GENERATOR=${CMAKE_GENERATOR}"
            "-DHORO_TEST_GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
            "-DHORO_TEST_GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
            "-DHORO_TEST_MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
            "-DHORO_TEST_COMPILER=${CMAKE_CXX_COMPILER}"
            "-DHORO_TEST_OSX_SYSROOT=${CMAKE_OSX_SYSROOT}"
            "-DHORO_TEST_OSX_DEPLOYMENT_TARGET=${CMAKE_OSX_DEPLOYMENT_TARGET}"
            "-DHORO_TEST_OSX_ARCHITECTURES=${CMAKE_OSX_ARCHITECTURES}"
            -P "${PROJECT_SOURCE_DIR}/tests/cmake/RunEditorCoreSdkConsumer.cmake")
    set_tests_properties(HoroEditorCoreSdkExternalConsumer PROPERTIES
        LABELS "editor;cmake;headless;sdk" RUN_SERIAL TRUE TIMEOUT 300)
endfunction()
