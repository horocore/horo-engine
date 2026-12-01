add_library(HoroSaveCatalog STATIC
        runtime/save/SaveCatalogErrors.cpp
        runtime/save/SaveNamespace.cpp
        runtime/save/SaveSlotMetadata.cpp
        runtime/save/SaveSlotIndex.cpp)
add_library(HoroEngine::SaveCatalog ALIAS HoroSaveCatalog)
target_compile_features(HoroSaveCatalog PUBLIC cxx_std_20)
target_link_libraries(HoroSaveCatalog PUBLIC HoroEngine::SaveApi)

add_library(HoroSaveManagerProjection STATIC
        runtime/save/SaveManagerProjection.cpp
        runtime/save/SaveManagerProjectionErrors.cpp)
add_library(HoroEngine::SaveManagerProjection ALIAS HoroSaveManagerProjection)
target_compile_features(HoroSaveManagerProjection PUBLIC cxx_std_20)
target_link_libraries(HoroSaveManagerProjection PUBLIC HoroEngine::SaveCatalog)
