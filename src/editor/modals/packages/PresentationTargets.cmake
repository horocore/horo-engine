add_library(HoroEditorPackageModalInternal STATIC "${CMAKE_CURRENT_LIST_DIR}/PackageModal.cpp")
target_compile_features(HoroEditorPackageModalInternal PUBLIC cxx_std_20)
target_link_libraries(HoroEditorPackageModalInternal
    PUBLIC HoroEditorGuiContext HoroEngine::EditorModalHost HoroEngine::EditorPackageAdapters
    PRIVATE HoroEngine::EditorDesignSystem HoroEngine::EditorLocalization HoroEngine::PackageActivationTypes)

set(_horo_package_modal_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/editor-package-modal")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/PackageModal.h"
    "${_horo_package_modal_headers}/editor/modals/packages/PackageModal.h")
target_include_directories(HoroEditorPackageModalInternal
    INTERFACE "$<BUILD_INTERFACE:${_horo_package_modal_headers}>")
horo_configure_target_header_boundary(HoroEditorPackageModalInternal NO_PRIVATE_SOURCE_ROOT)
