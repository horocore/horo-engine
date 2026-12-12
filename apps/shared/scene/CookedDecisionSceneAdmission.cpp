#include "CookedDecisionSceneAdmission.h"

#include "CommittedSceneAssets.h"
#include "Horo/AI/AIErrors.h"
#include "Horo/AI/AISceneActivation.h"
#include "Horo/AI/EnvironmentQuerySourceCodec.h"
#include "Horo/Application/ProjectAiSettings.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Prefab/CookedPrefab.h"
#include "Horo/Prefab/PrefabErrors.h"
#include "Horo/Runtime/Scene/BuiltinSceneComponents.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"
#include "Horo/Scene/PrefabComponentProjection.h"

#include <algorithm>
#include <map>
#include <new>
#include <ranges>
#include <set>

namespace Horo::Application::Internal {
    namespace {
        using Catalog = std::vector<AI::AiControllerDescriptor>;
        using Plan = std::shared_ptr<const AI::CookedDecisionPlan>;

        struct ControllerSelection final {
            Assets::AssetId artifact;
            std::optional<Assets::AssetId> prefab;
            std::shared_ptr<const CookedSceneLocalPolicySelection> localPolicy;
            std::optional<AI::AiControllerComponent> authored;
            bool foundInPrefab{};
        };

        using Selections = std::map<AI::ControllerTypeId, ControllerSelection>;
        using Descriptors = std::map<AI::ControllerTypeId, AI::AiControllerDescriptor>;

        using QueryInventory = std::map<AI::QueryId, const Assets::AssetCookArtifact *>;

        /** @brief Retains the verified identity inventory separately from the executable closure. */
        struct QueryAdmission final {
            std::optional<QueryInventory> inventory;
            CookedSceneQueryPlanCatalog plans;
        };

        /** @brief Validates recipe identities without binding providers for unselected artifacts. */
        Result<QueryInventory> ReadQueryInventory(const CommittedSceneAssets &committed, const CancellationToken &cancellation) {
            using Loaded = Result<QueryInventory>;
            QueryInventory queries;
            for (const auto &artifact : committed.Artifacts()) {
                if (cancellation.IsCancellationRequested())
                    return Loaded::Failure(JobCancelled().ErrorValue());
                if (artifact.type.Value() != AI::EnvironmentQuerySourceAssetType)
                    continue;
                const auto id = AI::EnvironmentQueryCookedCodec::ReadIdentity(artifact.payload);
                if (id.HasError())
                    return Loaded::Failure(id.ErrorValue());
                if (!queries.emplace(id.Value(), &artifact).second)
                    return Loaded::Failure(MakeError(AI::AIErrors::EnvironmentQueryIdentityConflict));
            }
            return Loaded::Success(std::move(queries));
        }

        /** @brief Validates exact query output identity before publishing a controller, loading queries only when referenced. */
        Result<void> ValidateQueryOutput(const AI::BehaviorTreeQueryOutput &output, const CookedDecisionSceneAdmissionInput &input,
                                         const CancellationToken &cancellation, QueryAdmission &queries,
                                         std::span<const AI::DecisionPlanBlackboardBinding> bindings) {
            if (!input.querySchema)
                return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
            if (!queries.inventory) {
                auto loaded = ReadQueryInventory(input.committed, cancellation);
                if (loaded.HasError())
                    return Result<void>::Failure(loaded.ErrorValue());
                queries.inventory.emplace(std::move(loaded).Value());
            }
            auto query = queries.plans.find(output.query);
            if (query == queries.plans.end()) {
                if (cancellation.IsCancellationRequested())
                    return JobCancelled();
                const auto source = queries.inventory->find(output.query);
                if (source == queries.inventory->end())
                    return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
                const auto &artifact = *source->second;
                auto plan = AI::EnvironmentQueryCookedCodec::Decode(artifact.payload, *input.querySchema);
                if (plan.HasError())
                    return Result<void>::Failure(plan.ErrorValue());
                auto admitted = std::make_shared<const AI::EnvironmentQueryPlan>(std::move(plan).Value());
                query = queries.plans.emplace(output.query, CookedSceneQueryPlan{std::move(admitted), artifact.payloadDigest}).first;
            }
            const auto &result = query->second.plan->ResultSchema();
            const auto kind = input.querySchema->Find(result.itemType)->kind;
            if (result.id != output.result || result.version != output.resultVersion || result.itemType != output.item)
                return Result<void>::Failure(MakeError(AI::AIErrors::EnvironmentQueryVersionIncompatible));
            const auto key = std::ranges::find(bindings, output.key, &AI::DecisionPlanBlackboardBinding::key);
            if (key == bindings.end())
                return Result<void>::Failure(MakeError(AI::AIErrors::BlackboardValueTypeMismatch));
            const bool acceptsPoint = kind == AI::QueryItemKind::Point && key->kind == AI::BlackboardValueKind::WorldCoordinate;
            const bool acceptsActor = kind == AI::QueryItemKind::Actor && key->kind == AI::BlackboardValueKind::EntityReference;
            if (!acceptsPoint && !acceptsActor)
                return Result<void>::Failure(MakeError(AI::AIErrors::BlackboardValueTypeMismatch));
            return Result<void>::Success();
        }

        /** @brief Checks query dependencies throughout the selected compiled graph closure. */
        Result<void> ValidatePlanQueries(const AI::CookedDecisionPlan &plan, const CookedDecisionSceneAdmissionInput &input,
                                         const CancellationToken &cancellation, QueryAdmission &queries) {
            for (const auto &graph : plan.Graphs()) {
                for (const auto &node : graph.providerProperties) {
                    for (const auto &property : node.properties) {
                        const auto *output = std::get_if<AI::BehaviorTreeQueryOutput>(&property.value);
                        if (!output)
                            continue;
                        const auto keys = graph.bindings->BindingsForNode(node.node);
                        if (auto checked = ValidateQueryOutput(*output, input, cancellation, queries, keys); checked.HasError())
                            return checked;
                    }
                }
            }
            return Result<void>::Success();
        }

        /** @brief The decision/schema contract is shared by callers of one controller; enable/capability flags are per agent. */
        [[nodiscard]] bool MatchesDecision(const AI::AiControllerComponent &left, const AI::AiControllerComponent &right) noexcept {
            return left.decisionAsset == right.decisionAsset && left.decisionKind == right.decisionKind &&
                   left.blackboardSchema == right.blackboardSchema;
        }

        /** @brief One controller identity must resolve to one decision root and blackboard contract. */
        Result<void> CaptureController(ControllerSelection &selection, const AI::AiControllerComponent &authored) {
            if (selection.authored && !MatchesDecision(*selection.authored, authored))
                return Result<void>::Failure(
                    MakeError(AI::AIErrors::DescriptorConflict, "One selected AI controller has conflicting authored decision bindings."));
            selection.authored = authored;
            return Result<void>::Success();
        }

        /** @brief Reads only the typed AI components of one entity from the committed runtime template. */
        Result<Runtime::RuntimeComponentSet> ProjectPrefabAi(const Prefab::CookedPrefabEntity &entity) {
            Runtime::RuntimeComponentSet result;
            std::optional<Runtime::PrimitiveMeshDescriptor> unused;
            for (const auto &member : entity.members) {
                const auto *component = std::get_if<Prefab::RawComponentPayload>(&member);
                if (!component)
                    continue;
                const auto kind = Runtime::FindBuiltinSceneComponent(component->component.typeId.Value());
                if (kind != Runtime::BuiltinSceneComponentKind::AiController && kind != Runtime::BuiltinSceneComponentKind::AiAgent)
                    continue;
                if (auto projected = SceneSource::ProjectPrefabBuiltinComponent(*component, result, unused); projected.HasError())
                    return Result<Runtime::RuntimeComponentSet>::Failure(projected.ErrorValue());
            }
            return Result<Runtime::RuntimeComponentSet>::Success(std::move(result));
        }

        /** @brief Reads the same HPFB payload and typed projection that the real Prefab provider uses at spawn time. */
        Result<void> SelectPrefabControllers(Selections &selections, const Assets::AssetId id, const CommittedSceneAssets &committed,
                                             const Prefab::PrefabLimitProfile &limits, const CancellationToken &cancellation) {
            const auto *artifact = committed.Find(id);
            if (!artifact)
                return Result<void>::Failure(MakeError(Prefab::PrefabErrors::AssetNotFound,
                                                       "Selected AI prefab is absent from the committed runtime template catalog."));
            if (artifact->type.Value() != "core.prefab")
                return Result<void>::Failure(
                    MakeError(Prefab::PrefabErrors::DependencyTypeMismatch, "Selected AI prefab has the wrong committed asset type."));
            auto prefab = Prefab::CookedPrefab::Parse(std::as_bytes(std::span{artifact->payload}), id, limits);
            if (prefab.HasError())
                return Result<void>::Failure(prefab.ErrorValue());
            for (const auto &entity : prefab.Value().Data().entities) {
                if (cancellation.IsCancellationRequested())
                    return JobCancelled();
                auto components = ProjectPrefabAi(entity);
                if (components.HasError())
                    return Result<void>::Failure(components.ErrorValue());
                const auto &controller = components.Value().aiController;
                if (!controller)
                    continue;
                const auto found = selections.find(controller->controller);
                if (found == selections.end() || found->second.prefab != id)
                    continue;
                if (!components.Value().aiAgent)
                    return Result<void>::Failure(MakeError(AI::AIErrors::ControllerDescriptorIncompatible,
                                                           "The selected prefab controller has no typed AI agent on its entity."));
                if (auto captured = CaptureController(found->second, *controller); captured.HasError())
                    return captured;
                found->second.foundInPrefab = true;
            }
            return Result<void>::Success();
        }

        /** @brief Resolves explicit asset selections before decision decoding, once per selected template. */
        /** @brief Checks selected controller declarations against the same authored identity. */
        Result<void> SelectAuthoredControllers(std::span<const Runtime::RuntimeEntityDefinition> entities, Selections &selections,
                                                const CancellationToken &cancellation) {
            for (const auto &entity : entities) {
                if (cancellation.IsCancellationRequested())
                    return JobCancelled();
                const auto &controller = entity.components.aiController;
                if (!controller)
                    continue;
                const auto found = selections.find(controller->controller);
                if (found != selections.end())
                    if (auto captured = CaptureController(found->second, *controller); captured.HasError())
                        return captured;
            }
            return Result<void>::Success();
        }

        Result<Selections> SelectControllers(const Runtime::RuntimeSceneDefinition &scene, const CookedDecisionSceneAdmissionInput &input,
                                             const Prefab::PrefabLimitProfile &prefabLimits, const CancellationToken &cancellation,
                                             std::span<const Runtime::RuntimeEntityDefinition> reducedPopulation) {
            Selections selections;
            std::set<Assets::AssetId> templates;
            for (const auto &binding : input.bindings) {
                if (!binding.controller.IsValid() || !binding.artifact.IsValid() || (binding.prefab && !binding.prefab->IsValid()))
                    return Result<Selections>::Failure(MakeError(AI::AIErrors::ControllerDescriptorMissing,
                                                                 "Cooked AI selection requires exact controller and asset identities."));
                if (!selections.emplace(binding.controller, ControllerSelection{binding.artifact, binding.prefab, binding.localPolicy})
                         .second)
                    return Result<Selections>::Failure(
                        MakeError(AI::AIErrors::DescriptorConflict, "A controller has multiple cooked asset selections."));
                if (binding.prefab)
                    templates.insert(*binding.prefab);
            }
            if (!selections.empty()) {
                if (auto authored = SelectAuthoredControllers(scene.Entities(), selections, cancellation); authored.HasError())
                    return Result<Selections>::Failure(authored.ErrorValue());
                if (auto reduced = SelectAuthoredControllers(reducedPopulation, selections, cancellation); reduced.HasError())
                    return Result<Selections>::Failure(reduced.ErrorValue());
            }
            for (const auto id : templates) {
                if (cancellation.IsCancellationRequested())
                    return Result<Selections>::Failure(JobCancelled().ErrorValue());
                if (auto resolved = SelectPrefabControllers(selections, id, input.committed, prefabLimits, cancellation);
                    resolved.HasError())
                    return Result<Selections>::Failure(resolved.ErrorValue());
            }
            return Result<Selections>::Success(std::move(selections));
        }

        /** @brief Uses an explicit descriptor or the exact authored binding; does not manufacture optional provider metadata. */
        Result<AI::AiControllerDescriptor *> ResolveDescriptor(Descriptors &descriptors, const AI::ControllerTypeId identity,
                                                               const AI::AiControllerComponent *authored) {
            using Resolved = Result<AI::AiControllerDescriptor *>;
            if (const auto existing = descriptors.find(identity); existing != descriptors.end()) {
                auto &descriptor = existing->second;
                if (descriptor.cookedPlan)
                    return Resolved::Failure(MakeError(AI::AIErrors::DescriptorConflict));
                if (authored && (descriptor.decisionAsset != authored->decisionAsset || descriptor.decisionKind != authored->decisionKind))
                    return Resolved::Failure(MakeError(AI::AIErrors::ControllerDescriptorIncompatible));
                return Resolved::Success(&descriptor);
            }
            if (!authored)
                return Resolved::Failure(MakeError(AI::AIErrors::ControllerDescriptorMissing,
                                                   "A cooked controller selection needs a Scene declaration or an explicit descriptor."));
            if (descriptors.size() >= AI::MaximumAiSceneAgents)
                return Resolved::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
            auto [inserted, _] = descriptors.emplace(identity, AI::AiControllerDescriptor{.controller = identity,
                                                                                          .decisionAsset = authored->decisionAsset,
                                                                                          .decisionKind = authored->decisionKind});
            return Resolved::Success(&inserted->second);
        }

        /** @brief Materializes typed schema definitions from the exact committed generation when none were supplied explicitly. */
        Result<AI::DecisionCompilationEnvironment> ResolveEnvironment(const CookedDecisionSceneAdmissionInput &input,
                                                                      const CancellationToken &cancellation) {
            using Environment = Result<AI::DecisionCompilationEnvironment>;
            auto environment = input.environment;
            if (!environment.schemas.empty() || input.bindings.empty())
                return Environment::Success(std::move(environment));

            for (const auto &artifact : input.committed.Artifacts()) {
                if (cancellation.IsCancellationRequested())
                    return Environment::Failure(JobCancelled().ErrorValue());
                if (artifact.type.Value() != AI::BlackboardSchemaAssetType)
                    continue;
                if (environment.schemas.size() >= AI::DecisionAssetValidationHardLimits::Schemas)
                    return Environment::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
                auto schema = AI::BlackboardSchemaCodec::Decode(artifact.payload);
                if (schema.HasError())
                    return Environment::Failure(schema.ErrorValue());
                environment.schemas.emplace_back(std::make_shared<const AI::BlackboardSchema>(std::move(schema).Value()));
            }
            if (environment.schemas.empty())
                return Environment::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaMissing));
            const auto identity = [](const auto &schema) {
                return std::pair{schema->Identity(), schema->Version()};
            };
            std::ranges::sort(environment.schemas, {}, identity);
            if (std::ranges::adjacent_find(environment.schemas, {}, identity) != environment.schemas.end())
                return Environment::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaAmbiguous));
            return Environment::Success(std::move(environment));
        }

        /** @brief Decodes a previously authenticated artifact against the live captured registry and exact declared family. */
        [[nodiscard]] Result<Plan> DecodePlan(const AI::DecisionCompilationEnvironment &environment, AI::DecisionCodecLimits limits,
                                              const Assets::AssetCookArtifact &artifact) {
            auto compiled = AI::DecisionPlanCodec::DecodeCooked(artifact.payload, environment, limits);
            if (compiled.HasError())
                return Result<Plan>::Failure(compiled.ErrorValue());
            if (!compiled.Value().plan) {
                auto error = MakeError(AI::AIErrors::ControllerDescriptorIncompatible);
                for (const auto &finding : compiled.Value().validation.Diagnostics())
                    error.diagnostics.emplace_back(DiagnosticCode{std::string{finding.code.Value()}}, finding.severity, finding.message,
                                                   finding.source, finding.path);
                return Result<Plan>::Failure(std::move(error));
            }
            return Result<Plan>::Success(std::move(compiled).Value().plan);
        }

        /** @brief Retains one plan per full artifact identity and bounds aggregate compiled storage. */
        [[nodiscard]] Result<Plan> AcquirePlan(const AI::DecisionCompilationEnvironment &environment, AI::DecisionCodecLimits limits,
                                               const Assets::AssetCookArtifact &artifact, std::map<Assets::AssetId, Plan> &plans,
                                               std::uint64_t &remaining) {
            if (const auto found = plans.find(artifact.id); found != plans.end())
                return Result<Plan>::Success(found->second);
            auto decoded = DecodePlan(environment, limits, artifact);
            if (decoded.HasError())
                return decoded;
            const auto bytes = decoded.Value()->Storage().compiledBytes;
            if (bytes > remaining)
                return Result<Plan>::Failure(
                    MakeError(AI::AIErrors::AgentCapacityExceeded, "Cooked AI startup exceeded its compiled storage budget."));
            remaining -= bytes;
            plans.emplace(artifact.id, decoded.Value());
            return decoded;
        }

        /** @brief Replaces projected binding metadata only after matching the existing declared root and exact schema. */
        [[nodiscard]] Result<void> BindPlan(AI::AiControllerDescriptor &descriptor, Plan plan, const AI::AiControllerComponent *authored) {
            const auto graphs = plan->Graphs();
            const auto root = std::ranges::find(graphs, plan->Root(), &AI::DecisionCompiledGraph::asset);
            if (plan->Root() != descriptor.decisionAsset || root == graphs.end() || !root->bindings ||
                (descriptor.blackboardSchema && root->bindings->BlackboardSchema() != descriptor.blackboardSchema) ||
                root->bindings->Kind() != descriptor.decisionKind)
                return Result<void>::Failure(MakeError(AI::AIErrors::ControllerDescriptorIncompatible,
                                                       "Cooked AI artifact does not match the declared root, family, or schema."));
            const auto schema = root->bindings->BlackboardSchema();
            if (authored && (!schema || schema->Identity() != authored->blackboardSchema))
                return Result<void>::Failure(MakeError(AI::AIErrors::ControllerDescriptorIncompatible,
                                                       "Cooked AI schema does not match the selected Scene controller."));
            descriptor.blackboardSchema = schema;
            descriptor.decisionPlan = root->bindings;
            descriptor.cookedPlan = std::move(plan);
            return AI::ValidateAiControllerDescriptor(descriptor);
        }

        Result<void> AddLocalPolicy(CookedSceneLocalPolicyCatalog &models, const AI::AiControllerDescriptor &descriptor,
                                    const CookedSceneLocalPolicySelection &selection, const CommittedSceneAssets &committed,
                                    std::uint64_t &remaining) {
            const auto *artifact = committed.Find(selection.artifact);
            if (!artifact || artifact->type.Value() != AI::LocalPolicyAssetType)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetActivationInvalid,
                                                       "Selected local policy is absent or has the wrong asset type."));
            if (selection.blackboard && (!descriptor.blackboardSchema || descriptor.blackboardSchema->Identity() != selection.blackboard))
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaInvalid));
            if (selection.featureKeys.size() > AI::LocalLearnedPolicy::MaximumFeatures)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            const auto storage = sizeof(AI::LocalLearnedPolicy) + sizeof(AI::AiSceneLocalPolicyBinding) +
                                 selection.featureKeys.size() * sizeof(AI::BlackboardKeyId);
            if (storage > remaining)
                return Result<void>::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
            auto model = AI::LocalLearnedPolicy::DecodeCooked(artifact->payload, artifact->payloadDigest, selection.target, selection.tasks,
                                                              selection.blackboard);
            if (model.HasError())
                return Result<void>::Failure(std::move(model).ErrorValue());
            AI::AiSceneLocalPolicyBinding binding{std::make_shared<const AI::LocalLearnedPolicy>(std::move(model).Value()),
                                                  selection.tasks, selection.featureKeys};
            if (!binding.featureKeys.empty()) {
                if (descriptor.decisionKind != AI::DecisionPlanKind::Utility || !descriptor.blackboardSchema)
                    return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaInvalid));
                if (auto validated = binding.ValidateFeatures(*descriptor.blackboardSchema); validated.HasError())
                    return validated;
            }
            models.emplace(descriptor.controller, std::make_shared<const AI::AiSceneLocalPolicyBinding>(std::move(binding)));
            remaining -= storage;
            return Result<void>::Success();
        }

        /** @brief Captures independent public descriptors; all validation occurs before the app constructs its Scene participant. */
        [[nodiscard]] Result<Catalog> Admit(const std::span<const AI::AiControllerDescriptor> catalog,
                                            const Runtime::RuntimeSceneDefinition &scene, const CookedDecisionSceneAdmissionInput &input,
                                            const Prefab::PrefabLimitProfile &prefabLimits, const CancellationToken &cancellation,
                                            CookedSceneQueryPlanCatalog *queryPlans, CookedSceneLocalPolicyCatalog *localPolicies,
                                            std::span<const Runtime::RuntimeEntityDefinition> reducedPopulation) {
            Descriptors descriptors;
            for (const auto &descriptor : catalog)
                if (!descriptors.emplace(descriptor.controller, descriptor).second)
                    return Result<Catalog>::Failure(MakeError(AI::AIErrors::DescriptorConflict));

            auto selected = SelectControllers(scene, input, prefabLimits, cancellation, reducedPopulation);
            if (selected.HasError())
                return Result<Catalog>::Failure(selected.ErrorValue());
            auto selections = std::move(selected).Value();
            if (input.additionalDeclarations && std::ranges::any_of(selections, [&](const auto &entry) {
                return !entry.second.authored && !entry.second.prefab && !descriptors.contains(entry.first);
            })) {
                auto additional = input.additionalDeclarations();
                if (additional.HasError())
                    return Result<Catalog>::Failure(std::move(additional).ErrorValue());
                if (auto captured = SelectAuthoredControllers(additional.Value(), selections, cancellation); captured.HasError())
                    return Result<Catalog>::Failure(std::move(captured).ErrorValue());
            }
            const auto environment = ResolveEnvironment(input, cancellation);
            if (environment.HasError())
                return Result<Catalog>::Failure(environment.ErrorValue());
            std::map<Assets::AssetId, Plan> plans;
            QueryAdmission queries;
            CookedSceneLocalPolicyCatalog models;
            auto remaining = input.limits.compilation.maximumCoreBytes;
            for (const auto &[identity, binding] : selections) {
                if (cancellation.IsCancellationRequested())
                    return Result<Catalog>::Failure(JobCancelled().ErrorValue());
                if (binding.prefab && !binding.foundInPrefab)
                    return Result<Catalog>::Failure(MakeError(AI::AIErrors::ControllerDescriptorMissing,
                                                              "The selected cooked prefab does not declare the AI controller."));
                const auto *authored = binding.authored ? &*binding.authored : nullptr;
                auto descriptor = ResolveDescriptor(descriptors, identity, authored);
                if (descriptor.HasError())
                    return Result<Catalog>::Failure(descriptor.ErrorValue());
                const auto *artifact = input.committed.Find(binding.artifact);
                if (!artifact)
                    return Result<Catalog>::Failure(
                        MakeError(AI::AIErrors::ControllerDescriptorMissing, "Selected cooked AI artifact is absent."));
                if (artifact->type.Value() != AI::DecisionAssetType(descriptor.Value()->decisionKind))
                    return Result<Catalog>::Failure(
                        MakeError(AI::AIErrors::ControllerDescriptorIncompatible, "Selected cooked AI artifact has the wrong family."));
                const bool alreadyAdmitted = plans.contains(artifact->id);
                auto plan = AcquirePlan(environment.Value(), input.limits, *artifact, plans, remaining);
                if (plan.HasError())
                    return Result<Catalog>::Failure(plan.ErrorValue());
                if (!alreadyAdmitted) {
                    if (auto checked = ValidatePlanQueries(*plan.Value(), input, cancellation, queries); checked.HasError())
                        return Result<Catalog>::Failure(checked.ErrorValue());
                }
                if (auto bound = BindPlan(*descriptor.Value(), std::move(plan).Value(), authored); bound.HasError())
                    return Result<Catalog>::Failure(bound.ErrorValue());
                if (binding.localPolicy) {
                    if (!localPolicies)
                        return Result<Catalog>::Failure(MakeError(AI::AIErrors::DecisionAssetActivationInvalid));
                    if (auto added = AddLocalPolicy(models, *descriptor.Value(), *binding.localPolicy, input.committed, remaining);
                        added.HasError())
                        return Result<Catalog>::Failure(std::move(added).ErrorValue());
                }
            }
            if (cancellation.IsCancellationRequested())
                return Result<Catalog>::Failure(JobCancelled().ErrorValue());

            Catalog admitted;
            admitted.reserve(descriptors.size());
            for (auto &[identity, descriptor] : descriptors)
                admitted.push_back(std::move(descriptor));
            if (queryPlans)
                *queryPlans = std::move(queries.plans);
            if (localPolicies)
                *localPolicies = std::move(models);
            return Result<Catalog>::Success(std::move(admitted));
        }
    }  // namespace

    /** @copydoc AdmitCookedSceneControllerReload */
    Result<std::shared_ptr<const AI::CookedDecisionPlan>> AdmitCookedSceneControllerReload(
        const CommittedSceneAssets &baseline, const CommittedSceneAssets &candidate, const Assets::AssetId scene,
        const Assets::AssetId artifact, const AI::AiControllerDescriptor &controller,
        std::shared_ptr<const AI::DecisionNodeGeneration> providers, const AI::DecisionCodecLimits limits,
        const CancellationToken &cancellation) {
        using Reload = Result<std::shared_ptr<const AI::CookedDecisionPlan>>;
        if (cancellation.IsCancellationRequested())
            return Reload::Failure(JobCancelled().ErrorValue());
        const auto *activeScene = baseline.Find(scene);
        const auto *publishedScene = candidate.Find(scene);
        const auto *publishedPlan = candidate.Find(artifact);
        if (!activeScene || !publishedScene || activeScene->payloadDigest != publishedScene->payloadDigest || !publishedPlan ||
            publishedPlan->type.Value() != AI::DecisionAssetType(controller.decisionKind) || !controller.cookedPlan ||
            !controller.blackboardSchema || !providers)
            return Reload::Failure(MakeError(AI::AIErrors::DecisionAssetActivationInvalid,
                                             "The committed cook must retain the active Scene and the selected controller asset."));

        const auto schemaAsset = [](const Assets::AssetCookArtifact &entry) {
            return entry.type.Value() == AI::BlackboardSchemaAssetType;
        };
        auto before = baseline.Artifacts() | std::views::filter(schemaAsset);
        auto after = candidate.Artifacts() | std::views::filter(schemaAsset);
        if (!std::ranges::equal(before, after, [](const auto &left, const auto &right) {
            return left.id == right.id && left.payloadDigest == right.payloadDigest;
        }))
            return Reload::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaIncompatible));

        try {
            const AI::DecisionCompilationEnvironment source{.nodes = std::move(providers)};
            const CookedDecisionSceneBinding binding{.controller = controller.controller, .artifact = artifact};
            auto resolved = ResolveEnvironment({baseline, source, std::span{&binding, 1}, limits, {}}, cancellation);
            if (resolved.HasError())
                return Reload::Failure(std::move(resolved).ErrorValue());
            auto environment = std::move(resolved).Value();
            auto &schemas = environment.schemas;
            const auto schema = std::ranges::find_if(schemas, [&](const auto &current) {
                return current->Identity() == controller.blackboardSchema->Identity() &&
                       current->Version() == controller.blackboardSchema->Version();
            });
            if (schema == schemas.end())
                return Reload::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaMissing));
            *schema = controller.blackboardSchema;
            auto plan = DecodePlan(environment, limits, *publishedPlan);
            if (plan.HasError())
                return plan;
            if (cancellation.IsCancellationRequested())
                return Reload::Failure(JobCancelled().ErrorValue());
            auto descriptor = controller;
            if (auto bound = BindPlan(descriptor, plan.Value(), nullptr); bound.HasError())
                return Reload::Failure(bound.ErrorValue());
            return plan;
        } catch (const std::bad_alloc &) {
            return Reload::Failure(MakeError(AI::AIErrors::DecisionAssetStorageUnavailable));
        }
    }

    Result<std::vector<CookedDecisionSceneBinding>> ConfigureSceneLocalPolicies(const std::span<const CookedDecisionSceneBinding> bindings,
                                                                                const ProjectLocalPolicySettings *policy,
                                                                                const AssetCookTargetId &target) {
        using Configured = Result<std::vector<CookedDecisionSceneBinding>>;
        try {
            std::vector<CookedDecisionSceneBinding> result{bindings.begin(), bindings.end()};
            if (!policy)
                return Configured::Success(std::move(result));
            for (auto &binding : result) {
                const auto selected = std::ranges::find(policy->controllers, binding.controller, &ProjectLocalPolicyController::controller);
                if (selected == policy->controllers.end())
                    continue;
                if (target != policy->packageTarget || binding.localPolicy)
                    return Configured::Failure(MakeError(AI::AIErrors::DecisionAssetActivationInvalid));
                binding.localPolicy = std::make_shared<const CookedSceneLocalPolicySelection>(
                    CookedSceneLocalPolicySelection{selected->artifact, policy->target, policy->tasks, policy->blackboard,
                                                    selected->featureKeys});
            }
            return Configured::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Configured::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
        }
    }

    /** @copydoc AdmitCookedSceneControllers */
    Result<Catalog> AdmitCookedSceneControllers(const std::span<const AI::AiControllerDescriptor> catalog,
                                                const Runtime::RuntimeSceneDefinition &scene,
                                                const CookedDecisionSceneAdmissionInput &input,
                                                const Prefab::PrefabLimitProfile &prefabLimits, const CancellationToken &cancellation,
                                                CookedSceneQueryPlanCatalog *queryPlans, CookedSceneLocalPolicyCatalog *localPolicies) {
        return AdmitCookedSceneControllers(catalog, scene, input, prefabLimits, cancellation, queryPlans, localPolicies, {});
    }

    /** @copydoc AdmitCookedSceneControllers */
    Result<Catalog> AdmitCookedSceneControllers(const std::span<const AI::AiControllerDescriptor> catalog,
                                                const Runtime::RuntimeSceneDefinition &scene,
                                                const CookedDecisionSceneAdmissionInput &input,
                                                const Prefab::PrefabLimitProfile &prefabLimits, const CancellationToken &cancellation,
                                                CookedSceneQueryPlanCatalog *queryPlans, CookedSceneLocalPolicyCatalog *localPolicies,
                                                const std::span<const Runtime::RuntimeEntityDefinition> reducedPopulation) {
        if (catalog.size() > AI::MaximumAiSceneAgents || input.bindings.size() > AI::MaximumAiSceneAgents)
            return Result<Catalog>::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
        try {
            return Admit(catalog, scene, input, prefabLimits, cancellation, queryPlans, localPolicies, reducedPopulation);
        } catch (const std::bad_alloc &) {
            return Result<Catalog>::Failure(MakeError(AI::AIErrors::AgentCapacityExceeded));
        }
    }
}  // namespace Horo::Application::Internal
