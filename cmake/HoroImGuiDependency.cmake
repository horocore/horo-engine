include_guard(GLOBAL)
include(FetchContent)

set(HORO_IMGUI_REVISION
    "993fa347495860ed44b83574254ef2a317d0c14f"
)

FetchContent_Declare(
    imgui
    BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/imgui-build"
    URL https://codeload.github.com/ocornut/imgui/tar.gz/${HORO_IMGUI_REVISION}
    URL_HASH SHA256=a543367a7b45959d7ea21eeac808e26d3b2264ebc6d59b5046135791e97f4ca9
)
FetchContent_MakeAvailable(imgui)

if(HORO_ENABLE_IMGUI_UI_TESTS)
    set(HORO_IMGUI_TEST_ENGINE_REVISION
        "4018a79b61da483544ccbfbc2f6e8e85a35c2cbc"
    )
    FetchContent_Declare(
        imgui_test_engine
        BINARY_DIR "${CMAKE_BINARY_DIR}/_deps/imgui_test_engine-build"
        URL https://codeload.github.com/ocornut/imgui_test_engine/tar.gz/${HORO_IMGUI_TEST_ENGINE_REVISION}
        URL_HASH SHA256=f1000a41eb9daf48f4d75091254304db017b49ead5f10a43d8942c46bcce5575
    )
    FetchContent_MakeAvailable(imgui_test_engine)
endif()

add_library(HoroThirdPartyImGui STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
)

if(HORO_ENABLE_IMGUI_UI_TESTS)
    target_sources(HoroThirdPartyImGui PRIVATE
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_capture_tool.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_context.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_coroutine.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_engine.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_exporters.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_perftool.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_ui.cpp
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine/imgui_te_utils.cpp
    )
    target_include_directories(HoroThirdPartyImGui PRIVATE
        ${imgui_test_engine_SOURCE_DIR}
        ${imgui_test_engine_SOURCE_DIR}/imgui_test_engine
    )
endif()
add_library(HoroThirdParty::ImGui ALIAS HoroThirdPartyImGui)

target_compile_features(HoroThirdPartyImGui PUBLIC cxx_std_20)
# Committed IME input must retain Unicode scalars above U+FFFF in every ImGui consumer.
target_compile_definitions(HoroThirdPartyImGui PUBLIC IMGUI_USE_WCHAR32)
target_include_directories(HoroThirdPartyImGui
    PUBLIC
        ${imgui_SOURCE_DIR}
)
target_compile_definitions(HoroThirdPartyImGui
    PUBLIC
        GL_SILENCE_DEPRECATION
)
if(HORO_ENABLE_IMGUI_UI_TESTS)
    target_compile_definitions(HoroThirdPartyImGui
        PUBLIC
            IMGUI_ENABLE_TEST_ENGINE
            IMGUI_TEST_ENGINE_ENABLE_COROUTINE_STDTHREAD_IMPL=1
            IMGUI_TEST_ENGINE_ENABLE_STD_FUNCTION=1
    )
endif()
