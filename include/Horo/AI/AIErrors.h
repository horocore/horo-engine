#pragma once

/**
 * @file AIErrors.h
 * @brief Stable gameplay-AI contract errors independent of runtime storage.
 */

#include "Horo/Foundation/ErrorCode.h"
#include "Horo/Foundation/ProcessDataImport.h"

namespace Horo::AI::AIErrors {
    /** @brief A custom sense factory or evaluation failed or returned invalid bounded output. */
    extern const ErrorCodeDescriptor PerceptionProviderFailed;
    /** @brief An environment-query generator or test threw instead of returning its typed provider result. */
    extern const ErrorCodeDescriptor EnvironmentQueryProviderFailed;
    /** @brief Fixed-tick scheduler settings, registration or cooperative limits are invalid. */
    extern const ErrorCodeDescriptor SchedulerPolicyInvalid;
    /** @brief A cooperative owner or worker slice attempted work beyond its admitted allowance. */
    extern const ErrorCodeDescriptor SchedulerBudgetExhausted;
    /** @brief An admitted decision script failed to execute or returned an invalid callback result. */
    extern const ErrorCodeDescriptor DecisionScriptCallbackFailed;
    /** @brief Scheduler was called reentrantly, after closure, or with an invalid phase/clock. */
    extern const ErrorCodeDescriptor SchedulerPhaseInvalid;
    /** @brief Deterministic admission requires owner evaluation instead of timing-dependent worker jobs. */
    extern const ErrorCodeDescriptor SchedulerWorkerUnsupported;
    /** @brief A persistent AI identity uses its reserved zero representation. */
    extern HORO_ERROR_DESCRIPTOR_IMPORT const ErrorCodeDescriptor IdentityInvalid;
    /** @brief Two descriptors collide within one persistent identity domain. */
    extern const ErrorCodeDescriptor DescriptorConflict;
    /** @brief A descriptor set exceeds its bounded validation capacity. */
    extern const ErrorCodeDescriptor DescriptorLimitExceeded;
    /** @brief A runtime handle is malformed or belongs to another scene-runtime incarnation. */
    extern const ErrorCodeDescriptor HandleInvalid;
    /** @brief A runtime slot generation cannot advance without wrapping. */
    extern const ErrorCodeDescriptor GenerationExhausted;
    /** @brief AI task operation context is malformed or crosses runtime/agent generations. */
    extern const ErrorCodeDescriptor TaskContextInvalid;
    /** @brief An AI task lifecycle operation is illegal for its current state. */
    extern const ErrorCodeDescriptor TaskTransitionInvalid;
    /** @brief A failed AI task omitted a valid typed failure family or cause. */
    extern const ErrorCodeDescriptor TaskFailureInvalid;
    /** @brief A valid Navigation query found no complete path for an admitted movement task. */
    extern const ErrorCodeDescriptor NavigationTaskUnreachable;
    /** @brief The selected composition deliberately provides no gameplay-AI runtime. */
    extern const ErrorCodeDescriptor RuntimeUnavailable;
    /** @brief A gameplay-AI runtime or deterministic harness exhausted its declared capacity. */
    extern const ErrorCodeDescriptor TaskCapacityExceeded;
    /** @brief A blackboard schema or key descriptor has an invalid representation. */
    extern const ErrorCodeDescriptor BlackboardSchemaInvalid;
    /** @brief A blackboard schema or collection exceeds its fixed contract capacity. */
    extern const ErrorCodeDescriptor BlackboardLimitExceeded;
    /** @brief A blackboard value does not match its admitted key type. */
    extern const ErrorCodeDescriptor BlackboardValueTypeMismatch;
    /** @brief A blackboard value is non-finite, malformed, or an invalid stored reference. */
    extern const ErrorCodeDescriptor BlackboardValueInvalid;
    /** @brief An unavailable key or value type was supplied under a rejecting schema policy. */
    extern const ErrorCodeDescriptor BlackboardUnknownValueRejected;
    /** @brief Immutable blackboard schema or instance storage could not be allocated. */
    extern const ErrorCodeDescriptor BlackboardStorageUnavailable;
    /** @brief Blackboard runtime/schema/agent generation is stale or foreign. */
    extern const ErrorCodeDescriptor BlackboardInstanceStale;
    /** @brief Blackboard instance binding or required default layout is invalid. */
    extern const ErrorCodeDescriptor BlackboardInstanceInvalid;
    /** @brief Blackboard write batch is duplicate, oversized, or revision-stale. */
    extern const ErrorCodeDescriptor BlackboardBatchInvalid;
    /** @brief Blackboard revision or instance generation cannot advance without wrapping. */
    extern const ErrorCodeDescriptor BlackboardRevisionExhausted;
    /** @brief A blackboard observer registration or generation-fenced token is invalid. */
    extern const ErrorCodeDescriptor BlackboardObserverInvalid;
    /** @brief A blackboard instance has no free bounded observer slot. */
    extern const ErrorCodeDescriptor BlackboardObserverLimitExceeded;
    /** @brief A publication callback attempted to mutate its blackboard or observer registry. */
    extern const ErrorCodeDescriptor BlackboardReentrantMutation;
    /** @brief A perception descriptor, source, capability set, or listener dependency policy is malformed. */
    extern const ErrorCodeDescriptor PerceptionDescriptorInvalid;
    /** @brief A perception descriptor registry exceeds a configured hard-bounded capacity. */
    extern const ErrorCodeDescriptor PerceptionDescriptorLimitExceeded;
    /** @brief A stable perception type identity is contributed more than once. */
    extern const ErrorCodeDescriptor PerceptionDescriptorConflict;
    /** @brief A required sense or stimulus descriptor is not registered. */
    extern const ErrorCodeDescriptor PerceptionDependencyMissing;
    /** @brief A registered perception descriptor falls outside a listener's declared version interval. */
    extern const ErrorCodeDescriptor PerceptionDescriptorIncompatible;
    /** @brief Explicit host capabilities cannot satisfy a required listener. */
    extern const ErrorCodeDescriptor PerceptionCapabilityUnavailable;
    /** @brief Storage for an immutable perception descriptor snapshot is unavailable. */
    extern const ErrorCodeDescriptor PerceptionRegistryStorageUnavailable;
    /** @brief A perception-memory policy, typed observation, scene source, or liveness adapter is invalid. */
    extern const ErrorCodeDescriptor PerceptionMemoryInvalid;
    /** @brief Perception memory received a backward committed simulation tick. */
    extern const ErrorCodeDescriptor PerceptionMemoryTimeInvalid;
    /** @brief An authoritative gameplay perception event or its admission adapter is malformed. */
    extern const ErrorCodeDescriptor PerceptionEventInvalid;
    /** @brief Gameplay has not authorized this exact recipient or disclosure. */
    extern const ErrorCodeDescriptor PerceptionEventUnauthorized;
    /** @brief An event source, sender or recipient no longer has its exact scene generation. */
    extern const ErrorCodeDescriptor PerceptionEventStale;
    /** @brief The current recipient's perception filter rejects this event. */
    extern const ErrorCodeDescriptor PerceptionEventFiltered;
    /** @brief A spatial publication record or query violates its typed range/filter contract. */
    extern const ErrorCodeDescriptor PerceptionSpatialInvalid;
    /** @brief A spatial publication exceeds a hard participant capacity. */
    extern const ErrorCodeDescriptor PerceptionSpatialLimitExceeded;
    /** @brief A spatial publication has duplicate listener or source entity identities. */
    extern const ErrorCodeDescriptor PerceptionSpatialConflict;
    /** @brief A spatial publication uses a stale scene generation or non-increasing revision. */
    extern const ErrorCodeDescriptor PerceptionSpatialStale;
    /** @brief A spatial query refers to no listener in the immutable publication. */
    extern const ErrorCodeDescriptor PerceptionSpatialListenerMissing;
    /** @brief An environment-query asset or descriptor has an invalid typed representation. */
    extern const ErrorCodeDescriptor EnvironmentQuerySchemaInvalid;
    /** @brief Environment-query metadata exceeds a fixed admission bound. */
    extern const ErrorCodeDescriptor EnvironmentQueryLimitExceeded;
    /** @brief Stable environment-query stage, property, or descriptor identity is duplicated. */
    extern const ErrorCodeDescriptor EnvironmentQueryIdentityConflict;
    /** @brief A required environment-query descriptor is not registered. */
    extern const ErrorCodeDescriptor EnvironmentQueryDescriptorUnavailable;
    /** @brief A registered environment-query descriptor has an incompatible schema version. */
    extern const ErrorCodeDescriptor EnvironmentQueryVersionIncompatible;
    /** @brief An unknown environment-query stage was retained for authoring but cannot execute. */
    extern const ErrorCodeDescriptor EnvironmentQueryStageUnsupported;
    /** @brief A required context has no value or registered capture provider. */
    extern const ErrorCodeDescriptor EnvironmentQueryContextMissing;
    /** @brief A context references a retired entity, scene, or execution revision. */
    extern const ErrorCodeDescriptor EnvironmentQueryContextStale;
    /** @brief A context provider needs a capability absent from this scene composition. */
    extern const ErrorCodeDescriptor EnvironmentQueryContextCapabilityUnavailable;
    /** @brief A provider produced malformed, oversized, or wrong-kind context data. */
    extern const ErrorCodeDescriptor EnvironmentQueryContextInvalid;
    /** @brief A behavior-tree schema version, identity, or typed node/property contract is malformed. */
    extern const ErrorCodeDescriptor BehaviorTreeSchemaInvalid;
    /** @brief A behavior-tree source exceeds one of its finite node, edge, pin, or payload bounds. */
    extern const ErrorCodeDescriptor BehaviorTreeLimitExceeded;
    /** @brief Stable behavior-tree graph, node, edge, pin, or property identity is duplicated. */
    extern const ErrorCodeDescriptor BehaviorTreeIdentityConflict;
    /** @brief A behavior-tree edge, root, child, service, or pin relationship is invalid. */
    extern const ErrorCodeDescriptor BehaviorTreeTopologyInvalid;
    /** @brief A behavior-tree topology contains a directed cycle. */
    extern const ErrorCodeDescriptor BehaviorTreeCycle;
    /** @brief Immutable behavior-tree asset storage is unavailable. */
    extern const ErrorCodeDescriptor BehaviorTreeStorageUnavailable;
    /** @brief A decision asset identity, kind, version, or typed validation contract is malformed. */
    extern const ErrorCodeDescriptor DecisionAssetSchemaInvalid;
    /** @brief A decision asset catalog, node, dependency, requirement, or diagnostic exceeds a fixed bound. */
    extern const ErrorCodeDescriptor DecisionAssetLimitExceeded;
    /** @brief A required decision node descriptor is not registered. */
    extern const ErrorCodeDescriptor DecisionAssetDescriptorMissing;
    /** @brief More than one compatible decision node descriptor claims one stable type identity. */
    extern const ErrorCodeDescriptor DecisionAssetDescriptorAmbiguous;
    /** @brief A decision node descriptor exists but no version is compatible with the authored requirement. */
    extern const ErrorCodeDescriptor DecisionAssetDescriptorIncompatible;
    /** @brief A required blackboard schema identity is not registered. */
    extern const ErrorCodeDescriptor DecisionAssetSchemaMissing;
    /** @brief More than one compatible blackboard schema candidate claims one stable identity and version. */
    extern const ErrorCodeDescriptor DecisionAssetSchemaAmbiguous;
    /** @brief A registered blackboard schema version is outside the asset's authored compatibility range. */
    extern const ErrorCodeDescriptor DecisionAssetSchemaIncompatible;
    /** @brief A required stable blackboard key is absent from the selected schema. */
    extern const ErrorCodeDescriptor DecisionAssetBindingMissing;
    /** @brief Multiple incompatible binding contracts claim one stable blackboard key. */
    extern const ErrorCodeDescriptor DecisionAssetBindingAmbiguous;
    /** @brief A resolved blackboard key has the wrong typed kind or cardinality. */
    extern const ErrorCodeDescriptor DecisionAssetBindingTypeMismatch;
    /** @brief A resolved blackboard key does not grant the node's required mutability. */
    extern const ErrorCodeDescriptor DecisionAssetBindingAccessMismatch;
    /** @brief A resolved blackboard key cannot satisfy the node's required presence policy. */
    extern const ErrorCodeDescriptor DecisionAssetBindingPresenceMismatch;
    /** @brief A node requires a blackboard default that the selected schema does not provide. */
    extern const ErrorCodeDescriptor DecisionAssetBindingDefaultMissing;
    /** @brief A required subtree or subplan asset is not registered. */
    extern HORO_ERROR_DESCRIPTOR_IMPORT const ErrorCodeDescriptor DecisionAssetSubtreeMissing;
    /** @brief More than one subtree candidate claims one stable asset identity. */
    extern const ErrorCodeDescriptor DecisionAssetSubtreeAmbiguous;
    /** @brief A subtree candidate has the wrong plan kind or incompatible asset schema version. */
    extern const ErrorCodeDescriptor DecisionAssetSubtreeIncompatible;
    /** @brief The decision-asset dependency graph contains a bounded-cycle violation. */
    extern HORO_ERROR_DESCRIPTOR_IMPORT const ErrorCodeDescriptor DecisionAssetDependencyCycle;
    /** @brief A compiled decision plan or validation report could not allocate bounded storage. */
    extern const ErrorCodeDescriptor DecisionAssetStorageUnavailable;
    /** @brief An activation slot was offered a compilation without a clean immutable plan. */
    extern const ErrorCodeDescriptor DecisionAssetActivationInvalid;
    /** @brief An authored AI scene component has an invalid identity, schema, capability, or startup policy. */
    extern const ErrorCodeDescriptor SceneComponentInvalid;
    /** @brief An enabled controller has no matching immutable activation descriptor. */
    extern const ErrorCodeDescriptor ControllerDescriptorMissing;
    /** @brief An authored controller and its immutable activation descriptor disagree. */
    extern const ErrorCodeDescriptor ControllerDescriptorIncompatible;
    /** @brief The host cannot stage every capability required by an enabled controller. */
    extern const ErrorCodeDescriptor CapabilityUnavailable;
    /** @brief A detached AI scene candidate cannot be admitted or published. */
    extern const ErrorCodeDescriptor SceneActivationInvalid;
    /** @brief The bounded AI scene-agent capacity has been exhausted. */
    extern const ErrorCodeDescriptor AgentCapacityExceeded;
    /** @brief Canonical state has malformed, duplicate, missing, or over-limit data. */
    extern const ErrorCodeDescriptor CanonicalStateInvalid;
    /** @brief No unambiguous supported forward schema migration exists. */
    extern const ErrorCodeDescriptor CanonicalSchemaUnsupported;
    /** @brief A declared migration cannot preserve the source value contract. */
    extern const ErrorCodeDescriptor CanonicalMigrationFailed;
    /** @brief Scene, agent, schema, or runtime publication changed before restore. */
    extern const ErrorCodeDescriptor CanonicalRestoreStale;
    /** @brief Restore was cooperatively cancelled before publication. */
    extern const ErrorCodeDescriptor CanonicalRestoreCancelled;
}  // namespace Horo::AI::AIErrors
