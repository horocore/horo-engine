add_library(HoroSaveSceneContracts STATIC
        runtime/save/SaveErrors.cpp
        runtime/save/SaveIdentity.cpp
        runtime/save/SaveParticipantRegistry.cpp
        runtime/save/SaveRestoreReferenceContext.cpp)
add_library(HoroEngine::SaveSceneContracts ALIAS HoroSaveSceneContracts)
set_target_properties(HoroSaveSceneContracts PROPERTIES EXPORT_NAME SaveSceneContracts)
target_compile_features(HoroSaveSceneContracts PUBLIC cxx_std_20)
target_link_libraries(HoroSaveSceneContracts PUBLIC HoroEngine::Foundation)

add_library(HoroSaveApi STATIC runtime/save/SaveOperationSnapshot.cpp)
add_library(HoroEngine::SaveApi ALIAS HoroSaveApi)
target_compile_features(HoroSaveApi PUBLIC cxx_std_20)
target_link_libraries(HoroSaveApi PUBLIC HoroEngine::Foundation HoroEngine::SaveSceneContracts)
