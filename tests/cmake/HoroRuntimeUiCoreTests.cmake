add_executable(HoroRuntimeUiDocumentTests
        unit/runtime/ui/UiPresetTests.cpp
        unit/runtime/ui/UiElementCatalogTests.cpp
        unit/runtime/ui/UiElementAuthoringTests.cpp
        unit/runtime/ui/UiStyleAssetTests.cpp
        unit/runtime/ui/UiDocumentTests.cpp
        unit/runtime/ui/UiAssetLoadingTests.cpp
        unit/runtime/ui/UiDocumentSerializationTests.cpp
)
target_include_directories(HoroRuntimeUiDocumentTests PRIVATE ${PROJECT_SOURCE_DIR}/examples/ui-presets)
target_compile_features(HoroRuntimeUiDocumentTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiDocumentTests PRIVATE HoroEngine::RuntimeUiCore nlohmann_json::nlohmann_json)

add_executable(HoroRuntimeUiElementTreeTests
        unit/runtime/ui/UiElementTreeTests.cpp
)
target_compile_features(HoroRuntimeUiElementTreeTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiElementTreeTests PRIVATE HoroEngine::RuntimeUiCore)

add_executable(HoroRuntimeUiLayoutTests
        unit/runtime/ui/UiLayoutTests.cpp
)
target_compile_features(HoroRuntimeUiLayoutTests PRIVATE cxx_std_20)
target_link_libraries(HoroRuntimeUiLayoutTests PRIVATE HoroEngine::RuntimeUiCore)

add_executable(HoroRuntimeUiLayoutClippingTests
        unit/runtime/ui/UiLayoutClippingTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiLayoutClippingTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiLayoutClippingTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiLayoutClippingTests PRIVATE HoroEngine::RuntimeUiCore)

add_executable(HoroRuntimeUiPointerCaptureTests
        unit/runtime/ui/UiPointerCaptureTests.cpp
        support/AllocationProbe.cpp
)
target_compile_features(HoroRuntimeUiPointerCaptureTests PRIVATE cxx_std_20)
target_include_directories(HoroRuntimeUiPointerCaptureTests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(HoroRuntimeUiPointerCaptureTests PRIVATE HoroEngine::RuntimeUiCore)

if(HORO_ISOLATED_BUILD_MODULE)
    foreach(suite IN ITEMS Document ElementTree Layout LayoutClipping PointerCapture)
        horo_register_catch_test(HoroRuntimeUi${suite}Tests LABELS "native")
    endforeach()
endif()
