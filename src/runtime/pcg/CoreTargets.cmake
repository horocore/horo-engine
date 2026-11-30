add_library(HoroPCG STATIC
        runtime/pcg/api/PCGNodeCatalog.cpp
        runtime/pcg/api/PCGCpuEvaluator.cpp
        runtime/pcg/api/PCGCpuNodeDispatch.cpp
        runtime/pcg/api/PCGCookedPlan.cpp
        runtime/pcg/api/PCGErrors.cpp
        runtime/pcg/api/PCGGenerationPlan.cpp
        runtime/pcg/api/PCGGraphAsset.cpp
        runtime/pcg/api/PCGGraphAssetSerialization.cpp
        runtime/pcg/api/PCGGraphAssetValidation.cpp
        runtime/pcg/api/PCGGraphValidation.cpp
        runtime/pcg/api/PCGIdentity.cpp
        runtime/pcg/api/PCGPointSchema.cpp
        runtime/pcg/api/PCGPointCloudWorkspace.cpp
        runtime/pcg/api/PCGPointTransformation.cpp
        runtime/pcg/api/PCGPointTransformationKernels.cpp
        runtime/pcg/api/PCGPointNoise.cpp
        runtime/pcg/api/PCGPointFiltering.cpp
        runtime/pcg/api/PCGPointFilteringKernels.cpp
        runtime/pcg/api/PCGPointGeneration.cpp
        runtime/pcg/api/PCGPointGenerationAdmission.cpp
        runtime/pcg/api/PCGPointGenerationKernels.cpp
        runtime/pcg/api/PCGPointIdentity.cpp
        runtime/pcg/api/PCGProvenance.cpp
        runtime/pcg/api/PCGSpatialSnapshot.cpp
        runtime/pcg/api/PCGRegistry.cpp
        runtime/pcg/api/PCGAsyncOperation.cpp
)
add_library(HoroEngine::PCG ALIAS HoroPCG)
target_compile_features(HoroPCG PUBLIC cxx_std_20)
target_link_libraries(HoroPCG PUBLIC HoroEngine::Foundation)

add_library(HoroPCGSceneAdapter STATIC runtime/pcg/scene/SceneOutputAdapter.cpp)
add_library(HoroEngine::PCGSceneAdapter ALIAS HoroPCGSceneAdapter)
target_compile_features(HoroPCGSceneAdapter PUBLIC cxx_std_20)
target_link_libraries(HoroPCGSceneAdapter
        PUBLIC HoroEngine::PCG HoroEngine::SceneSource
        PRIVATE nlohmann_json::nlohmann_json
)
