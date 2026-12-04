add_executable(HoroD3D12InitializationTests
        unit/runtime/renderer/D3D12InitializationTests.cpp
)
target_compile_features(HoroD3D12InitializationTests PRIVATE cxx_std_20)
target_link_libraries(HoroD3D12InitializationTests PRIVATE
        HoroRenderD3D12TestingInternal)
horo_register_catch_test(HoroD3D12InitializationTests LABELS "native;renderer;d3d12;qualification")

add_executable(HoroD3D12ResourceTests
        unit/runtime/renderer/D3D12ResourceTests.cpp
        unit/runtime/renderer/D3D12ResourceLifetimeTests.cpp
        unit/runtime/renderer/D3D12ResourceTestSupport.h
)
target_compile_features(HoroD3D12ResourceTests PRIVATE cxx_std_20)
target_link_libraries(HoroD3D12ResourceTests PRIVATE
        HoroRenderD3D12TestingInternal)
if (WIN32)
    target_link_libraries(HoroD3D12ResourceTests PRIVATE d3d12 dxgi)
endif ()
horo_register_catch_test(HoroD3D12ResourceTests LABELS "native;renderer;d3d12;resources;qualification")

add_executable(HoroD3D12CommandTests
        unit/runtime/renderer/D3D12CommandAdmissionTests.cpp
        unit/runtime/renderer/D3D12CommandTests.cpp
        unit/runtime/renderer/D3D12CommandSynchronizationTests.cpp
        unit/runtime/renderer/D3D12CommandTestSupport.h
)
target_compile_features(HoroD3D12CommandTests PRIVATE cxx_std_20)
target_link_libraries(HoroD3D12CommandTests PRIVATE
        HoroRenderD3D12TestingInternal)
if (WIN32)
    target_link_libraries(HoroD3D12CommandTests PRIVATE d3d12 dxgi)
endif ()
horo_register_catch_test(HoroD3D12CommandTests LABELS "native;renderer;d3d12;commands;qualification")
