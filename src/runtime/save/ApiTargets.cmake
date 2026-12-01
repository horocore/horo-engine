add_library(HoroSaveApi STATIC
        runtime/save/SaveErrors.cpp
        runtime/save/SaveIdentity.cpp
        runtime/save/SaveOperationSnapshot.cpp
        runtime/save/SaveParticipantRegistry.cpp
        runtime/save/SaveRestoreReferenceContext.cpp)
add_library(HoroEngine::SaveApi ALIAS HoroSaveApi)
target_compile_features(HoroSaveApi PUBLIC cxx_std_20)
target_link_libraries(HoroSaveApi PUBLIC HoroEngine::Foundation)
