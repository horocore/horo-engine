# Portable AI targets shared by the module profile and products.

add_library(HoroAIBuiltinQuerySourcePropertiesInternal INTERFACE)
set(_horo_builtin_query_source_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/ai-builtin-query-source")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/compile/BuiltinQuerySourceProperties.h"
    "${_horo_builtin_query_source_headers}/BuiltinQuerySourceProperties.h")
target_include_directories(HoroAIBuiltinQuerySourcePropertiesInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_builtin_query_source_headers}>")

add_library(HoroAIQueryCacheStorageInternal INTERFACE)
set(_horo_query_cache_storage_headers "${CMAKE_CURRENT_BINARY_DIR}/internal/ai-query-cache-storage")
horo_forward_build_header("${CMAKE_CURRENT_LIST_DIR}/api/QueryCacheEntry.h"
    "${_horo_query_cache_storage_headers}/QueryCacheEntry.h")
target_include_directories(HoroAIQueryCacheStorageInternal INTERFACE
    "$<BUILD_INTERFACE:${_horo_query_cache_storage_headers}>")

add_library(HoroAI STATIC
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionActionAdapter.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionBlackboardRetarget.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionCallAdapter.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionClosureLayout.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionCompilationBuilder.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionCookedCodec.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionEnvironmentIdentity.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionGraphCompiler.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionGraphInstance.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionGraphReservation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionGraphLowering.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionMemoryMeasure.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionProviderAdmission.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceCodec.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceMachine.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceUtility.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceProvider.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionUtilityLowering.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/UtilityDecision.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionUtilityRuntime.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceReachability.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceTree.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/DecisionSourceValues.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/AICanonicalStateRecord.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/BlackboardSchemaSourceCodec.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/DecisionNodeRegistration.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/DecisionNodeExecutor.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AICapabilityDescriptors.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AICanonicalState.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AIEvaluationEvidence.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AIReplayEvidence.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BlackboardCanonicalState.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AISceneComponents.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AITaskLifecycle.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AITaskContinuation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AITaskJobService.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AITaskScheduler.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AiReducedPopulation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/SymbolicPlanning.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/LocalLearnedPolicy.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NpcDialogue.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BehaviorTree.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BehaviorTreeExecutionPlan.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BehaviorTreeInstance.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/DecisionWakePolicy.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BehaviorTreeTaskExecution.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BlackboardInstance.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/BlackboardSchema.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/DecisionAssetPlan.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/DecisionAssetValidation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/StateMachinePlan.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/StateMachineInstance.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/EnvironmentQueryAsset.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/integration/BuiltinQuerySchema.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/integration/EnvironmentQueryGameplayRegistry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/EnvironmentQuerySourceCodec.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/compile/EnvironmentQueryAuthoring.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/EnvironmentQueryRegistry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/EnvironmentQueryScoring.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/QueryResultCacheLimits.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/UtilitySelector.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/NullAIRuntime.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/AiDecisionTaskReservation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/PerceptionDescriptorRegistry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/registration/PerceptionSenseGeneration.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/registration/PerceptionSenseInstance.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/PerceptionEventRouting.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/PerceptionFiltering.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/api/PerceptionMemory.cpp"
)
add_library(HoroEngine::AI ALIAS HoroAI)
target_compile_features(HoroAI PUBLIC cxx_std_20)
target_link_libraries(HoroAI PUBLIC HoroEngine::Foundation HoroEngine::AISceneModel)
