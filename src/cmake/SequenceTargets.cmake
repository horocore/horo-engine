add_library(HoroCinematicSequenceAsset STATIC
        runtime/cinematic/model/CinematicErrors.cpp
        runtime/cinematic/model/CinematicIdentity.cpp
        runtime/cinematic/model/CurveSampling.cpp
        runtime/cinematic/model/SequenceAsset.cpp
        runtime/cinematic/model/SequenceAssetWriter.cpp
        runtime/cinematic/model/SequenceAssetCook.cpp
        runtime/cinematic/model/CompositeClipPlan.cpp
)
add_library(HoroEngine::CinematicSequenceAsset ALIAS HoroCinematicSequenceAsset)
target_compile_features(HoroCinematicSequenceAsset PUBLIC cxx_std_20)
target_include_directories(HoroCinematicSequenceAsset PRIVATE "${PROJECT_SOURCE_DIR}/src/foundation/json")
target_link_libraries(HoroCinematicSequenceAsset
        PUBLIC HoroEngine::Foundation HoroEngine::AssetIdentity
        PRIVATE nlohmann_json::nlohmann_json)

add_library(HoroEditorSequenceTimelineModel STATIC editor/core/sequence/SequenceTimelineModel.cpp)
add_library(HoroEngine::EditorSequenceTimelineModel ALIAS HoroEditorSequenceTimelineModel)
target_compile_features(HoroEditorSequenceTimelineModel PUBLIC cxx_std_20)
target_link_libraries(HoroEditorSequenceTimelineModel PUBLIC HoroEngine::CinematicSequenceAsset)
