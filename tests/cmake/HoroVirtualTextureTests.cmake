add_executable(HoroVirtualTextureImportTests unit/runtime/virtual_texture/SourceImportTests.cpp)
target_compile_features(HoroVirtualTextureImportTests PRIVATE cxx_std_20)
target_link_libraries(HoroVirtualTextureImportTests PRIVATE HoroEngine::VirtualTextureImport)
horo_register_catch_test(HoroVirtualTextureImportTests LABELS "unit;assets;headless")

add_executable(HoroVirtualTextureCookTests
        unit/runtime/virtual_texture/PageExtractionTests.cpp
        unit/runtime/virtual_texture/PageEncodingTests.cpp
)
target_compile_features(HoroVirtualTextureCookTests PRIVATE cxx_std_20)
target_link_libraries(HoroVirtualTextureCookTests PRIVATE HoroEngine::VirtualTextureCook)
horo_register_catch_test(HoroVirtualTextureCookTests LABELS "unit;assets;headless")
