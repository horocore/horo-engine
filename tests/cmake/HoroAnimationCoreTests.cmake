# Separate allocation harness: the API suite has its own operator new counter.
add_executable(HoroAnimationGraphValueAllocationTests
        support/AllocationProbe.cpp
        unit/runtime/animation/AnimationGraphValueAllocationTests.cpp)
target_compile_features(HoroAnimationGraphValueAllocationTests PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationGraphValueAllocationTests PRIVATE
        HoroEngine::AnimationRuntime HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec)
horo_register_catch_test(HoroAnimationGraphValueAllocationTests LABELS "unit;animation;headless;allocation")

add_executable(HoroAnimationApiTests
        unit/runtime/animation/AnimationActionTests.cpp
        unit/runtime/animation/AnimationActionNotifyTests.cpp
        unit/runtime/animation/AnimationClipEventTests.cpp
        unit/runtime/animation/AnimationClipNotifyTests.cpp
        unit/runtime/animation/AnimationSyncNotifyTests.cpp
        unit/runtime/animation/AnimationSequenceTests.cpp
        unit/runtime/animation/AnimationBlendTreeTests.cpp
        unit/runtime/animation/AnimationSyncGroupTests.cpp
        unit/runtime/animation/AnimationStateMachineTests.cpp
        unit/runtime/animation/AnimationStateGraphInstanceTests.cpp
        unit/runtime/animation/AnimationStateGraphCompilerTests.cpp
        unit/runtime/animation/AnimationGraphTests.cpp
        unit/runtime/animation/AnimationGraphBindingTests.cpp
        unit/runtime/animation/AnimationGraphInstanceTests.cpp
        unit/runtime/animation/AnimationGraphCookedProgramTests.cpp
        unit/runtime/animation/AnimationClipSceneProgramTests.cpp
        unit/runtime/animation/AnimationGraphSceneCommitTests.cpp
        unit/runtime/animation/AnimationPoseCompositionTests.cpp
        unit/runtime/animation/AnimationParameterTests.cpp
        unit/runtime/animation/AnimationGraphSourceTests.cpp
        unit/runtime/animation/AnimationCompressionTests.cpp
        unit/runtime/animation/AnimationClipTests.cpp
        unit/runtime/animation/AnimationComponentTests.cpp
        unit/runtime/animation/AnimationIdentityTests.cpp
        unit/runtime/animation/PoseStorageTests.cpp
        unit/runtime/animation/SkeletonAssetTests.cpp
        unit/runtime/animation/SkeletalMeshSkinningTests.cpp
)
target_compile_features(HoroAnimationApiTests PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationApiTests PRIVATE HoroEngine::CinematicMediaBridge HoroEngine::AnimationRuntime HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec nlohmann_json::nlohmann_json)
target_link_libraries(HoroAnimationApiTests PRIVATE HoroAnimationStateMachineInternal HoroAnimationGraphCommitInternal HoroAnimationClipProgramInternal)
horo_register_catch_test(HoroAnimationApiTests LABELS "unit;animation;headless")

add_executable(HoroAnimationCookedAssetTests
        unit/runtime/animation/AnimationCookedPayloadTests.cpp)
target_compile_features(HoroAnimationCookedAssetTests PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationCookedAssetTests PRIVATE
        HoroEngine::AnimationCookedAssets HoroEngine::AnimationRuntime
        HoroEngine::AnimationGraphSourceCodec nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroAnimationCookedAssetTests LABELS "unit;animation;assets;headless")

add_executable(HoroAnimationAssetSourceTests
        unit/runtime/animation/AnimationAssetSourceTests.cpp)
target_compile_features(HoroAnimationAssetSourceTests PRIVATE cxx_std_20)
target_include_directories(HoroAnimationAssetSourceTests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/support ${CMAKE_CURRENT_SOURCE_DIR}/unit/runtime/animation)
target_link_libraries(HoroAnimationAssetSourceTests PRIVATE
        HoroEngine::AnimationAssetSourceCodec HoroEngine::AnimationRuntime HoroEngine::AnimationGraphSourceCodec nlohmann_json::nlohmann_json)
horo_register_catch_test(HoroAnimationAssetSourceTests LABELS "unit;animation;source;headless")

add_executable(HoroAnimationGraphPublicHeaderConsumer support/AnimationGraphPublicHeaderConsumer.cpp)
target_compile_features(HoroAnimationGraphPublicHeaderConsumer PRIVATE cxx_std_20)
target_link_libraries(HoroAnimationGraphPublicHeaderConsumer PRIVATE HoroEngine::AnimationRuntime HoroEngine::AnimationApi HoroEngine::AnimationGraphSourceCodec)
add_test(NAME HoroAnimationGraphPublicHeaderConsumer COMMAND HoroAnimationGraphPublicHeaderConsumer)
set_tests_properties(HoroAnimationGraphPublicHeaderConsumer PROPERTIES LABELS "unit;animation;headless;public_headers;ci-windows")
