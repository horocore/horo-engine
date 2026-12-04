add_library(HoroRenderD3D12 STATIC
        runtime/renderer/modules/d3d12/D3D12Commands.cpp
        runtime/renderer/modules/d3d12/D3D12CommandAdmission.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommands.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommandPreparation.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommandSubmission.cpp
        runtime/renderer/modules/d3d12/D3D12NativeCommandBarriers.cpp
        runtime/renderer/modules/d3d12/D3D12Initialization.cpp
        runtime/renderer/modules/d3d12/D3D12NativeInitialization.cpp
        runtime/renderer/modules/d3d12/D3D12NativeResources.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceMemory.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceLifecycle.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceTransfers.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceViews.cpp
        runtime/renderer/modules/d3d12/D3D12ResourceConversions.cpp
)
add_library(HoroEngine::RenderD3D12 ALIAS HoroRenderD3D12)
target_compile_features(HoroRenderD3D12 PRIVATE cxx_std_20)
target_link_libraries(HoroRenderD3D12 PRIVATE HoroEngine::RenderApi)
if (WIN32)
    target_compile_definitions(HoroRenderD3D12 PRIVATE _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    target_link_libraries(HoroRenderD3D12 PRIVATE d3d12 dxgi ole32)
endif ()

# Tests receive only deliberate D3D12 startup/resource/command seams, never broad src visibility.
if (BUILD_TESTING)
    add_library(HoroRenderD3D12TestingInternal INTERFACE)
    set(_horo_d3d12_test_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/d3d12-testing")
    file(MAKE_DIRECTORY "${_horo_d3d12_test_headers}")
    foreach(_horo_d3d12_test_header IN ITEMS D3D12Initialization.h D3D12Resources.h D3D12NativeResources.h
            D3D12Commands.h D3D12CommandRuntime.h D3D12NativeCommands.h)
        horo_forward_build_header("${CMAKE_CURRENT_SOURCE_DIR}/runtime/renderer/modules/d3d12/${_horo_d3d12_test_header}"
            "${_horo_d3d12_test_headers}/${_horo_d3d12_test_header}")
    endforeach ()
    target_include_directories(HoroRenderD3D12TestingInternal INTERFACE "${_horo_d3d12_test_headers}")
    target_link_libraries(HoroRenderD3D12TestingInternal INTERFACE HoroEngine::RenderD3D12 HoroEngine::RenderApi)
endif ()
