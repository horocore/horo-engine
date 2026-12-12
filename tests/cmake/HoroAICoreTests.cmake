add_executable(HoroAISceneModelTests unit/runtime/ai/AISceneModelTests.cpp)
target_link_libraries(HoroAISceneModelTests PRIVATE HoroEngine::AISceneModel)
horo_register_catch_test(HoroAISceneModelTests LABELS "unit;ai;scene;headless;ci-windows;sonar-coverage")

add_executable(HoroAICoreTests
        support/AllocationProbe.cpp
        unit/runtime/ai/AICanonicalStateTests.cpp
        unit/runtime/ai/AIEvaluationEvidenceTests.cpp
        unit/runtime/ai/AIIdentityTests.cpp
        unit/runtime/ai/AISceneComponentsTests.cpp
        unit/runtime/ai/AITaskLifecycleTests.cpp
        unit/runtime/ai/BehaviorTreeTests.cpp
        unit/runtime/ai/BehaviorTreeRuntimeTests.cpp
        unit/runtime/ai/BehaviorTreeLifecycleTests.cpp
        unit/runtime/ai/BehaviorTreeAsyncTests.cpp
        unit/runtime/ai/BlackboardInstanceTests.cpp
        unit/runtime/ai/BlackboardSchemaTests.cpp
        unit/runtime/ai/DecisionAssetValidationTests.cpp
        unit/runtime/ai/DecisionWakePolicyTests.cpp
        unit/runtime/ai/StateMachineTests.cpp
        unit/runtime/ai/SymbolicPlanningTests.cpp
        unit/runtime/ai/LocalLearnedPolicyTests.cpp
        unit/runtime/ai/NpcDialogueTests.cpp
        unit/runtime/ai/EnvironmentQuerySchemaTests.cpp
        unit/runtime/ai/NullAIRuntimeTests.cpp
        unit/runtime/ai/PerceptionDescriptorRegistryTests.cpp
        unit/runtime/ai/PerceptionSenseProviderTests.cpp
)
target_link_libraries(HoroAICoreTests PRIVATE HoroEngine::AI)
target_include_directories(HoroAICoreTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
horo_register_catch_test(HoroAICoreTests LABELS "unit;ai;headless")

add_executable(HoroDecisionGraphCompilerTests
        unit/runtime/ai/DecisionGraphCompilerTests.cpp
        unit/runtime/ai/DecisionGraphRuntimeTests.cpp
        unit/runtime/ai/DecisionPlanCodecTests.cpp
        unit/runtime/ai/UtilityDecisionTests.cpp
)
target_link_libraries(HoroDecisionGraphCompilerTests PRIVATE HoroEngine::AI)
target_include_directories(HoroDecisionGraphCompilerTests PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/support")
horo_register_catch_test(HoroDecisionGraphCompilerTests LABELS "unit;ai;headless"
    PROPERTIES TIMEOUT 90)

add_dependencies(HoroAICoreTests HoroAIPublicHeaderConsumer HoroAISceneModelPublicHeaderConsumer)
