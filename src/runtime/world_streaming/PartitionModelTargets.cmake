add_library(HoroWorldPartitionModel STATIC
    runtime/world_streaming/OriginRebaseTransactionErrors.cpp
    runtime/world_streaming/OriginShiftPolicyErrors.cpp
    runtime/world_streaming/SharedAssetResidencyErrors.cpp
    runtime/world_streaming/StreamingConcurrencyErrors.cpp
    runtime/world_streaming/StreamingDesiredState.cpp
    runtime/world_streaming/StreamingEvictionPolicyErrors.cpp
    runtime/world_streaming/StreamingFailurePolicyErrors.cpp
    runtime/world_streaming/StreamingFairQueueErrors.cpp
    runtime/world_streaming/StreamingFeatureBudgetErrors.cpp
    runtime/world_streaming/StreamingSourceDescriptor.cpp
    runtime/world_streaming/StreamingSourceRange.cpp
    runtime/world_streaming/WorldAuthoringContract.cpp
    runtime/world_streaming/WorldCellQuantization.cpp
    runtime/world_streaming/WorldPackageChunkErrors.cpp
    runtime/world_streaming/WorldPartitionDescriptor.cpp
    runtime/world_streaming/WorldSpanningObjectPlan.cpp
    runtime/world_streaming/WorldSpatialAssignment.cpp
    runtime/world_streaming/WorldSpatialObjectDescriptor.cpp
    runtime/world_streaming/WorldStreamingErrors.cpp
    runtime/world_streaming/WorldStreamingIdentity.cpp
    runtime/world_streaming/WorldStreamingLifecycleErrors.cpp
    runtime/world_streaming/WorldStreamingMetricErrors.cpp
    runtime/world_streaming/WorldStreamingTraceErrors.cpp)
add_library(HoroEngine::WorldPartitionModel ALIAS HoroWorldPartitionModel)
target_compile_features(HoroWorldPartitionModel PUBLIC cxx_std_20)
target_link_libraries(HoroWorldPartitionModel PUBLIC HoroEngine::FoundationCore HoroEngine::AssetIdentity)
