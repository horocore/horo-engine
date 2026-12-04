#include "Horo/Application/BlackboardUsageReview.h"

#include "BlackboardUsageSceneSources.h"
#include "DecisionCookState.h"
#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/ProjectMutation.h"

#include <algorithm>
#include <array>
#include <ranges>

namespace Horo::Application {
    /** @brief Holds the bounded source captures needed for byte-exact review revalidation. */
    class BlackboardUsageCommitEvidence final {
    public:
        const Assets::AssetRegistry *registry;
        Assets::AssetCookInputSnapshot ai;
        std::optional<Assets::AssetCookInputSnapshot> hierarchy;
    };

    namespace {
        constexpr AI::DecisionCompilationLimits GraphLimits;
        constexpr std::size_t MaximumDecisionSources = AI::DecisionAssetValidationHardLimits::Schemas + GraphLimits.maximumAssets;
        constexpr std::size_t MaximumQuerySources = 256;
        constexpr std::size_t MaximumScenePrefabSources = 256;
        using BlackboardUsageSources::AddGap;
        using BlackboardUsageSources::MaximumFindings;
        using BlackboardUsageSources::OwnerKind;
        constexpr auto MaximumSourceBytes = std::max(AI::DecisionCodecLimits{}.maximumBytes, AI::EnvironmentQuerySourceCodec::MaximumBytes);
        constexpr std::uint64_t MaximumCapturedBytes = 64ULL * 1024ULL * 1024ULL;

        /** @brief Checks the engine's typed Decision families through the canonical asset-type identities. */
        bool IsDecision(std::string_view type) {
            return type == DecisionBehaviorTreeSourceType || type == DecisionStateMachineSourceType || type == DecisionUtilitySourceType;
        }

        /** @brief Holds the decision and query source closure separately from Scene and Prefab sources. */
        struct SourceSelection final {
            std::vector<Assets::AssetId> ai;
            std::vector<Assets::AssetId> hierarchy;
            std::size_t queryCount{};
            std::size_t decisionCount{};
            bool hierarchyComplete{true};

            /** @brief Admits one registered AI source within its family budget. */
            Result<void> AddAi(Assets::AssetId asset, bool query) {
                auto &count = query ? queryCount : decisionCount;
                if (const auto limit = query ? MaximumQuerySources : MaximumDecisionSources; count == limit)
                    return Result<void>::Failure(
                        MakeError(query ? AI::AIErrors::EnvironmentQueryLimitExceeded : AI::AIErrors::DecisionAssetLimitExceeded));
                ai.push_back(asset);
                ++count;
                return Result<void>::Success();
            }
        };

        /** @brief Selects typed current registry sources and records any hierarchy inputs beyond the review budget. */
        Result<SourceSelection> SelectSources(const Assets::AssetRegistrySnapshot &registry, BlackboardUsageReview &review,
                                              const CancellationToken &cancellation) {
            using Selection = Result<SourceSelection>;
            SourceSelection selected;
            for (const auto &record : registry.Records()) {
                if (cancellation.IsCancellationRequested())
                    return Selection::Failure(MakeError(DecisionCookErrors::Cancelled));
                const auto &type = record.type.Value();
                const bool query = type == AI::EnvironmentQuerySourceAssetType;
                if (query || type == AI::BlackboardSchemaAssetType || IsDecision(type)) {
                    if (auto added = selected.AddAi(record.id, query); added.HasError())
                        return Selection::Failure(added.ErrorValue());
                } else if (const auto kind = OwnerKind(type)) {
                    if (selected.hierarchy.size() < MaximumScenePrefabSources)
                        selected.hierarchy.push_back(record.id);
                    else {
                        selected.hierarchyComplete = false;
                        if (auto gap = AddGap(review, {*kind, record.id, {}, MakeError(AI::AIErrors::DecisionAssetLimitExceeded)});
                            gap.HasError())
                            return Selection::Failure(gap.ErrorValue());
                    }
                }
            }
            return Selection::Success(std::move(selected));
        }

        /** @brief Retains the admitted structural source batch or explicit gaps without discarding Decision evidence. */
        Result<std::optional<Assets::AssetCookInputSnapshot>> CaptureHierarchy(const std::filesystem::path &root,
                                                                               const Assets::AssetRegistrySnapshot &registry,
                                                                               std::span<const Assets::AssetId> selected,
                                                                               BlackboardUsageReview &review,
                                                                               const CancellationToken &cancellation) {
            using Capture = Result<std::optional<Assets::AssetCookInputSnapshot>>;
            if (selected.empty())
                return Capture::Success(std::nullopt);
            const Assets::AssetCookLimits limits{.maximumSourceBytes = MaximumSourceBytes, .maximumAssets = MaximumScenePrefabSources};
            auto captured =
                Assets::AssetCookInputSnapshot::CaptureSelected(root, registry, selected, limits, MaximumCapturedBytes, cancellation);
            if (captured.HasValue())
                return Capture::Success(std::move(captured).Value());
            if (cancellation.IsCancellationRequested())
                return Capture::Failure(MakeError(DecisionCookErrors::Cancelled));
            for (const auto asset : selected) {
                // Every identity comes from the same captured registry's typed owner selection.
                const auto kind = OwnerKind(registry.Find(asset)->type.Value());
                if (auto gap = AddGap(review, {*kind, asset, {}, captured.ErrorValue()}); gap.HasError())
                    return Capture::Failure(gap.ErrorValue());
            }
            return Capture::Success(std::nullopt);
        }

        /** @brief Appends exact source and canonical sidecar identity commitments to the review. */
        void AppendStamp(BlackboardUsageReview &review, const Assets::AssetCookPinnedSource &file) {
            review.sources.push_back({file.record.id, file.sourceDigest, file.metadataDigest});
        }

        /** @brief Validates exact selected durable identity and rejects ambiguous semantic schema ownership. */
        Result<AI::BlackboardSchema> CaptureSchema(const Assets::AssetCookInputSnapshot &capture, BlackboardUsageSelection selection) {
            using Schema = Result<AI::BlackboardSchema>;
            std::optional<AI::BlackboardSchema> found;
            for (const auto &file : capture.Sources()) {
                if (file.record.type.Value() != AI::BlackboardSchemaAssetType)
                    continue;
                auto decoded = AI::BlackboardSchemaSourceCodec::Decode(file.bytes);
                if (decoded.HasError())
                    return Schema::Failure(decoded.ErrorValue());
                const auto &schema = decoded.Value().schema;
                const bool selectedSchema = schema.Identity() == selection.schema && schema.Version() == selection.version;
                if (file.record.id != selection.schemaAsset) {
                    if (selectedSchema)
                        return Schema::Failure(MakeError(AI::AIErrors::DecisionAssetSchemaAmbiguous));
                    continue;
                }
                if (!selectedSchema || file.sourceDigest != selection.source)
                    return Schema::Failure(MakeError(DecisionCookErrors::Stale));
                found.emplace(std::move(decoded).Value().schema);
            }
            return found ? Schema::Success(std::move(*found)) : Schema::Failure(MakeError(DecisionCookErrors::Invalid));
        }

        /** @brief Validates the selected key and optional explicit destination against the same captured schema. */
        Result<void> CheckSelection(const AI::BlackboardSchema &schema, const BlackboardUsageSelection &selection) {
            const auto keys = schema.Keys();
            const auto original = std::ranges::find(keys, selection.key, &AI::BlackboardKeyDescriptor::key);
            if (original == keys.end())
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            if (!selection.replacement)
                return Result<void>::Success();
            const auto replacement = std::ranges::find(keys, *selection.replacement, &AI::BlackboardKeyDescriptor::key);
            if (replacement == keys.end() || !AI::IsCompatibleBlackboardReplacement(*original, *replacement))
                return Result<void>::Failure(MakeError(AI::AIErrors::BlackboardValueTypeMismatch));
            return Result<void>::Success();
        }

        /** @brief Authored query result contract with the exact registered owner in the active snapshot. */
        struct QuerySource final {
            AI::QueryId id;
            AI::QueryResultSchema result;
            const Assets::AssetRecord *record;
        };

        /** @brief Indexes semantic query identities without compiling or executing contributed stages. */
        Result<std::vector<QuerySource>> IndexQueries(BlackboardUsageReview &review, const Assets::AssetCookInputSnapshot &capture,
                                                      const CancellationToken &cancellation) {
            using Index = Result<std::vector<QuerySource>>;
            std::vector<QuerySource> queries;
            for (const auto &file : capture.Sources()) {
                if (cancellation.IsCancellationRequested())
                    return Index::Failure(MakeError(DecisionCookErrors::Cancelled));
                if (file.record.type.Value() != AI::EnvironmentQuerySourceAssetType)
                    continue;
                if (const auto query = AI::EnvironmentQuerySourceCodec::Decode(file.bytes); query.HasValue()) {
                    queries.emplace_back(query.Value().Id(), query.Value().ResultSchema(), &file.record);
                } else if (auto gap =
                               AddGap(review, {BlackboardUsageGapKind::EnvironmentQueryBindings, file.record.id, {}, query.ErrorValue()});
                           gap.HasError()) {
                    return Index::Failure(gap.ErrorValue());
                }
            }
            std::ranges::sort(queries, {}, &QuerySource::id);
            return Index::Success(std::move(queries));
        }

        /** @brief Resolves a binding only when one registered asset provides its exact authored result contract. */
        Result<const Assets::AssetRecord *> ResolveQuery(std::span<const QuerySource> queries, const AI::BehaviorTreeQueryOutput &output) {
            using Resolved = Result<const Assets::AssetRecord *>;
            const auto matches = std::ranges::equal_range(queries, output.query, {}, &QuerySource::id);
            if (matches.empty())
                return Resolved::Failure(MakeError(AI::AIErrors::EnvironmentQueryDescriptorUnavailable));
            if (matches.size() != 1)
                return Resolved::Failure(MakeError(AI::AIErrors::EnvironmentQueryIdentityConflict));
            const auto &match = *matches.begin();
            if (match.result.id != output.result || match.result.version != output.resultVersion || match.result.itemType != output.item)
                return Resolved::Failure(MakeError(AI::AIErrors::EnvironmentQueryVersionIncompatible));
            return Resolved::Success(match.record);
        }

        /** @brief Retains the typed authoring occurrence even when its target needs repair. */
        Result<void> AppendQueryUsage(BlackboardUsageReview &review, const Assets::AssetRecord &decision,
                                      const AI::DecisionBlackboardQueryUse &use, std::span<const QuerySource> queries) {
            BlackboardQueryUsage usage{decision.id, std::string{decision.sourcePath.String()}, use};
            if (const auto target = ResolveQuery(queries, use.output); target.HasValue()) {
                usage.queryAsset = target.Value()->id;
                usage.queryPath = target.Value()->sourcePath.String();
            } else if (auto gap =
                           AddGap(review, {BlackboardUsageGapKind::EnvironmentQueryBindings, decision.id, use.node, target.ErrorValue()});
                       gap.HasError()) {
                return gap;
            }
            review.queryUsages.push_back(std::move(usage));
            return Result<void>::Success();
        }

        /** @brief Binds the selected key's authored outputs against the indexed source closure. */
        Result<void> AppendQueryUsages(BlackboardUsageReview &review, const Assets::AssetRecord &decision,
                                       std::span<const AI::DecisionBlackboardQueryUse> uses, std::span<const QuerySource> queries) {
            if (uses.size() > MaximumFindings - review.queryUsages.size())
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            for (const auto &use : uses)
                if (auto appended = AppendQueryUsage(review, decision, use, queries); appended.HasError())
                    return appended;
            return Result<void>::Success();
        }

        /** @brief Stages bounded replacement bytes and the exact source commitment for one registered graph. */
        Result<void> AppendRetarget(BlackboardUsageReview &review, const Assets::AssetCookPinnedSource &file,
                                    AI::DecisionGraphSource &graph, const AI::BlackboardSchema &schema,
                                    const AI::DecisionBlackboardProviderMetadata *providers, std::uint64_t &availableBytes) {
            if (!review.selection.replacement)
                return Result<void>::Success();
            const auto rewritten =
                AI::RetargetDecisionBlackboardKey(graph, schema, review.selection.key, *review.selection.replacement, providers);
            if (rewritten.HasError())
                return AddGap(review, {BlackboardUsageGapKind::DecisionRetarget, file.record.id, {}, rewritten.ErrorValue()});
            if (!rewritten.Value())
                return Result<void>::Success();
            auto encoded = AI::DecisionPlanCodec::EncodeSource(std::span{&graph, 1}, graph.asset);
            if (encoded.HasError())
                return AddGap(review, {BlackboardUsageGapKind::DecisionRetarget, file.record.id, {}, encoded.ErrorValue()});
            if (encoded.Value().size() > availableBytes)
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            availableBytes -= encoded.Value().size();
            review.decisionRetargets.push_back({{file.record.id, file.sourceDigest, file.metadataDigest}, std::move(encoded).Value()});
            return Result<void>::Success();
        }

        /** @brief Projects one admitted source while preserving exact unresolved or malformed source identities. */
        Result<void> InspectFile(BlackboardUsageReview &review, const Assets::AssetCookPinnedSource &file,
                                 const AI::BlackboardSchema &schema, const AI::DecisionBlackboardProviderMetadata *providers,
                                 std::span<const QuerySource> queries, std::uint64_t &availableBytes) {
            const auto unresolved = [&](const Error &error) {
                return AddGap(review, {BlackboardUsageGapKind::DecisionSource, file.record.id, {}, error});
            };
            auto graph = DecodeRegisteredDecisionGraphSource(file, GraphLimits);
            if (graph.HasError())
                return unresolved(graph.ErrorValue());
            if (graph.Value().blackboard != review.selection.schema || !graph.Value().blackboardVersion.Contains(review.selection.version))
                return Result<void>::Success();
            auto inspected = AI::InspectDecisionBlackboardUses(graph.Value(), review.selection.key, providers);
            if (inspected.HasError())
                return unresolved(inspected.ErrorValue());
            if (inspected.Value().uses.size() > MaximumFindings - review.uses.size() ||
                inspected.Value().unresolvedProviders.size() > MaximumFindings - review.gaps.size())
                return Result<void>::Failure(MakeError(AI::AIErrors::DecisionAssetLimitExceeded));
            for (auto &use : inspected.Value().uses)
                review.uses.push_back({file.record.id, graph.Value().asset, std::string{file.record.sourcePath.String()}, std::move(use)});
            for (const auto node : inspected.Value().unresolvedProviders)
                review.gaps.push_back({BlackboardUsageGapKind::DecisionProvider, file.record.id, node});
            if (auto appended = AppendQueryUsages(review, file.record, inspected.Value().queryOutputs, queries); appended.HasError())
                return appended;
            auto candidate = std::move(graph).Value();
            return AppendRetarget(review, file, candidate, schema, providers, availableBytes);
        }

        /** @brief Checks the durable key and inspects Decision sources against the same registered query capture. */
        Result<void> InspectAiSources(BlackboardUsageReview &review, const Assets::AssetCookInputSnapshot &capture,
                                      const AI::DecisionBlackboardProviderMetadata *providers, const CancellationToken &cancellation) {
            const auto schema = CaptureSchema(capture, review.selection);
            if (schema.HasError())
                return Result<void>::Failure(schema.ErrorValue());
            if (auto checked = CheckSelection(schema.Value(), review.selection); checked.HasError())
                return checked;
            const auto queries = IndexQueries(review, capture, cancellation);
            if (queries.HasError())
                return Result<void>::Failure(queries.ErrorValue());
            auto availableBytes = MaximumCapturedBytes;
            for (const auto &file : capture.Sources()) {
                if (cancellation.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
                AppendStamp(review, file);
                if (!IsDecision(file.record.type.Value()))
                    continue;
                if (auto inspected = InspectFile(review, file, schema.Value(), providers, queries.Value(), availableBytes);
                    inspected.HasError())
                    return inspected;
            }
            return Result<void>::Success();
        }

        /** @brief Overlays only the selected durable key while preserving all other schema contracts. */
        Result<void> OverlaySchema(DecisionCookDetail::State &state, const BlackboardUsageSelection &selection,
                                   const std::shared_ptr<const AI::BlackboardSchema> &proposed) {
            const auto existing = std::ranges::find_if(state.environment.schemas, [&selection](const auto &schema) {
                return schema->Identity() == selection.schema && schema->Version() == selection.version;
            });
            if (existing == state.environment.schemas.end() || proposed->Identity() != selection.schema ||
                proposed->Version() != selection.version || proposed->UnknownValuePolicy() != (*existing)->UnknownValuePolicy())
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            const auto prior = (*existing)->Keys();
            const auto candidate = proposed->Keys();
            const auto otherKeys = std::views::filter([&selection](const auto &key) {
                return key.key != selection.key;
            });
            if (!std::ranges::equal(prior | otherKeys, candidate | otherKeys))
                return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
            const auto original = std::ranges::find(prior, selection.key, &AI::BlackboardKeyDescriptor::key);
            const auto edited = std::ranges::find(candidate, selection.key, &AI::BlackboardKeyDescriptor::key);
            if (original == prior.end() || (edited != candidate.end() && (selection.replacement || *edited == *original)))
                return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
            *existing = proposed;
            return Result<void>::Success();
        }

        /** @brief Decodes one staged source in its original registry context and preserves semantic identity. */
        Result<void> OverlayDecision(DecisionCookDetail::State &state, const BlackboardDecisionRetarget &change) {
            const auto input = std::ranges::find(state.inputs, change.original.asset, &DecisionCookDetail::Input::asset);
            const auto *original = state.files->Find(change.original.asset);
            if (input == state.inputs.end() || !original || original->sourceDigest != change.original.source ||
                original->metadataDigest != change.original.metadata)
                return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
            const Assets::AssetCookPinnedSource candidate{original->record, change.candidate, original->sourceDigest,
                                                          original->metadataDigest};
            auto decoded = DecodeRegisteredDecisionGraphSource(candidate, state.limits);
            if (decoded.HasError())
                return Result<void>::Failure(decoded.ErrorValue());
            if (decoded.Value().asset != input->graph.asset)
                return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
            input->graph = std::move(decoded).Value();
            return Result<void>::Success();
        }

        /** @brief Runs the normal Decision cook admission against the exact captured plus overlaid project. */
        Result<std::size_t> ValidateRetarget(const BlackboardUsageReview &review, const Assets::AssetCookInputSnapshot &capture,
                                             const Assets::AssetRegistrySnapshot &registry, const BlackboardRetargetValidationInput &input,
                                             const CancellationToken &cancellation) {
            using Count = Result<std::size_t>;
            DecisionCookDetail::State state;
            state.files = std::make_shared<const Assets::AssetCookInputSnapshot>(capture);
            state.environment.nodes = input.nodes;
            state.limits = GraphLimits;
            state.maximumPreparedBytes = MaximumCapturedBytes;
            state.querySchema = input.queries;
            state.authoringValidation = true;
            if (auto captured = DecisionCookDetail::Capture(state, registry, cancellation); captured.HasError())
                return Count::Failure(captured.ErrorValue());
            if (auto overlaid = OverlaySchema(state, review.selection, input.proposedSchema); overlaid.HasError())
                return Count::Failure(overlaid.ErrorValue());
            for (const auto &change : review.decisionRetargets)
                if (auto overlaid = OverlayDecision(state, change); overlaid.HasError())
                    return Count::Failure(overlaid.ErrorValue());
            return DecisionCookDetail::ValidateSchemaRoots(state, review.selection.schema, review.selection.version, cancellation);
        }

        /** @brief Retains validation evidence alongside the read-only source review and typed blockers. */
        Result<void> RecordValidation(BlackboardUsageReview &review, const Assets::AssetCookInputSnapshot &capture,
                                      const Assets::AssetRegistrySnapshot &registry, const BlackboardRetargetValidationInput &input,
                                      const CancellationToken &cancellation) {
            if (!input.proposedSchema)
                return Result<void>::Success();
            const bool removesKey =
                !std::ranges::binary_search(input.proposedSchema->Keys(), review.selection.key, {}, &AI::BlackboardKeyDescriptor::key);
            if (removesKey && !review.selection.replacement && (!review.uses.empty() || !review.queryUsages.empty()))
                return AddGap(review, {BlackboardUsageGapKind::DecisionClosure,
                                       {},
                                       {},
                                       MakeError(DecisionCookErrors::Invalid, "The selected Blackboard key still has registered uses.")});
            const auto validated = ValidateRetarget(review, capture, registry, input, cancellation);
            if (validated.HasValue()) {
                std::weak_ptr<const AI::DecisionNodeGeneration> authority;
                if (validated.Value() != 0)
                    authority = input.nodes;
                review.decisionValidation.emplace(BlackboardDecisionValidation{validated.Value(), std::move(authority)});
                return Result<void>::Success();
            }
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
            return AddGap(review, {BlackboardUsageGapKind::DecisionClosure, {}, {}, validated.ErrorValue()});
        }

        /** @brief Adds Scene and Prefab evidence and verifies the separately bounded hierarchy capture. */
        Result<void> InspectHierarchy(BlackboardUsageReview &review, const std::filesystem::path &root,
                                      const Assets::AssetCookInputSnapshot &owners, const CancellationToken &cancellation) {
            if (auto inspected = BlackboardUsageSources::Inspect(review, root, owners, cancellation); inspected.HasError())
                return inspected;
            review.sources.reserve(review.sources.size() + owners.Sources().size());
            for (const auto &file : owners.Sources())
                AppendStamp(review, file);
            if (auto verified = owners.VerifyUnchanged(cancellation); verified.HasError())
                return verified;
            const std::array scopes{review.closure, owners.ClosureDigest()};
            review.closure = ComputeSha256(std::as_bytes(std::span{scopes}));
            return Result<void>::Success();
        }

        /** @brief Compares exact host provenance, including formerly present declarations that have expired. */
        template <typename T> bool SameAuthority(const std::weak_ptr<const T> &reviewed, const std::shared_ptr<const T> &current) noexcept {
            return !reviewed.owner_before(current) && !current.owner_before(reviewed) && reviewed.lock().get() == current.get();
        }

        /** @brief A nonempty validated Decision closure always needs the exact live compiler generation. */
        bool CurrentCommitAuthority(const BlackboardUsageReview &review,
                                    const std::shared_ptr<const AI::DecisionBlackboardProviderMetadata> &providers,
                                    const std::shared_ptr<const AI::DecisionNodeGeneration> &nodes) noexcept {
            const auto &validation = *review.decisionValidation;
            return SameAuthority(review.providers, providers) && SameAuthority(validation.nodes, nodes) &&
                   (nodes ? nodes->CanUse() : validation.roots == 0);
        }
    }  // namespace

    /** @copydoc CaptureBlackboardUsageReview */
    Result<BlackboardUsageReview> CaptureBlackboardUsageReview(const std::filesystem::path &root, const Assets::AssetRegistry &registry,
                                                               const std::optional<Assets::AssetRegistryRevision> completeInventory,
                                                               const Editor::ProjectMutationCoordinator &mutations,
                                                               const BlackboardUsageSelection selection,
                                                               std::shared_ptr<const AI::DecisionBlackboardProviderMetadata> providers,
                                                               const CancellationToken &cancellation,
                                                               const BlackboardRetargetValidationInput &validation,
                                                               const BlackboardPerceptionUsageScope perceptionScope) {
        using Review = Result<BlackboardUsageReview>;
        using enum BlackboardPerceptionUsageScope;
        if (perceptionScope != IncludeExternalBindings && perceptionScope != RegisteredProjectSources)
            return Review::Failure(MakeError(DecisionCookErrors::Invalid));
        if (!selection.schemaAsset.IsValid() || !selection.schema.IsValid() || !selection.key.IsValid() || selection.version == 0)
            return Review::Failure(MakeError(DecisionCookErrors::Invalid));
        if (cancellation.IsCancellationRequested())
            return Review::Failure(MakeError(DecisionCookErrors::Cancelled));
        const auto lease = mutations.TryAcquire({root, Editor::ProjectMutationOwner::Asset, "blackboard-usage-review"});
        if (lease.HasError())
            return Review::Failure(lease.ErrorValue());

        const auto pinned = registry.Snapshot();
        if (pinned.Revision().value == 0)
            return Review::Failure(MakeError(DecisionCookErrors::Stale));
        BlackboardUsageReview review{.selection = selection,
                                     .registry = pinned.Revision(),
                                     .providers = providers,
                                     .perceptionScope = perceptionScope};
        if (completeInventory != pinned.Revision())
            review.gaps.push_back({BlackboardUsageGapKind::RegistryInventory});
        if (perceptionScope == IncludeExternalBindings)
            review.gaps.push_back({BlackboardUsageGapKind::PerceptionPolicy});
        const auto selected = SelectSources(pinned, review, cancellation);
        if (selected.HasError())
            return Review::Failure(selected.ErrorValue());
        const Assets::AssetCookLimits limits{.maximumSourceBytes = MaximumSourceBytes,
                                             .maximumAssets = MaximumDecisionSources + MaximumQuerySources};
        const auto capture =
            Assets::AssetCookInputSnapshot::CaptureSelected(root, pinned, selected.Value().ai, limits, MaximumCapturedBytes, cancellation);
        if (capture.HasError())
            return Review::Failure(capture.ErrorValue());
        review.closure = capture.Value().ClosureDigest();
        review.sources.reserve(capture.Value().Sources().size());
        if (auto inspected = InspectAiSources(review, capture.Value(), providers.get(), cancellation); inspected.HasError())
            return Review::Failure(inspected.ErrorValue());
        if (auto checked = RecordValidation(review, capture.Value(), pinned, validation, cancellation); checked.HasError())
            return Review::Failure(checked.ErrorValue());
        const auto hierarchy = CaptureHierarchy(root, pinned, selected.Value().hierarchy, review, cancellation);
        if (hierarchy.HasError())
            return Review::Failure(hierarchy.ErrorValue());
        if (const auto &owners = hierarchy.Value()) {
            if (auto inspected = InspectHierarchy(review, root, *owners, cancellation); inspected.HasError())
                return Review::Failure(inspected.ErrorValue());
        }
        std::ranges::sort(review.sources, {}, &BlackboardUsageSourceStamp::asset);
        if (const auto verified = capture.Value().VerifyUnchanged(cancellation); verified.HasError())
            return Review::Failure(verified.ErrorValue());
        if (registry.Snapshot().Revision() != review.registry)
            return Review::Failure(MakeError(DecisionCookErrors::Stale));
        if (perceptionScope == RegisteredProjectSources && review.decisionValidation && completeInventory == review.registry &&
            selected.Value().hierarchyComplete && (hierarchy.Value() || selected.Value().hierarchy.empty()))
            review.commitEvidence = std::make_shared<const BlackboardUsageCommitEvidence>(
                BlackboardUsageCommitEvidence{&registry, capture.Value(), hierarchy.Value()});
        return Review::Success(std::move(review));
    }

    /** @copydoc VerifyBlackboardUsageCommitFence */
    Result<void> VerifyBlackboardUsageCommitFence(const std::filesystem::path &root, const Assets::AssetRegistry &registry,
                                                  const Editor::ProjectMutationLease &lease, const BlackboardUsageReview &review,
                                                  const std::shared_ptr<const AI::DecisionBlackboardProviderMetadata> &currentProviders,
                                                  const std::shared_ptr<const AI::DecisionNodeGeneration> &currentNodes,
                                                  const CancellationToken &cancellation) {
        const auto stale = [] {
            return Result<void>::Failure(MakeError(DecisionCookErrors::Stale));
        };
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
        if (!lease.ProtectsProject(root))
            return stale();
        if (review.perceptionScope != BlackboardPerceptionUsageScope::RegisteredProjectSources || !review.commitEvidence ||
            !review.decisionValidation)
            return Result<void>::Failure(MakeError(DecisionCookErrors::Invalid));
        const auto &evidence = *review.commitEvidence;
        if (evidence.registry != &registry || evidence.ai.SourceRoot() != root || evidence.ai.Registry().Revision() != review.registry)
            return stale();
        const auto current = [&] {
            return registry.Snapshot().Revision() == review.registry && CurrentCommitAuthority(review, currentProviders, currentNodes);
        };
        if (!current())
            return stale();

        const auto verify = [&](const Assets::AssetCookInputSnapshot &capture) -> Result<void> {
            const auto rechecked = capture.VerifyUnchanged(cancellation);
            if (rechecked.HasValue())
                return Result<void>::Success();
            return Result<void>::Failure(
                WrapError(cancellation.IsCancellationRequested() ? DecisionCookErrors::Cancelled : DecisionCookErrors::Stale,
                          rechecked.ErrorValue()));
        };
        if (const auto ai = verify(evidence.ai); ai.HasError())
            return ai;
        if (evidence.hierarchy) {
            if (const auto hierarchy = verify(*evidence.hierarchy); hierarchy.HasError())
                return hierarchy;
        }
        if (cancellation.IsCancellationRequested())
            return Result<void>::Failure(MakeError(DecisionCookErrors::Cancelled));
        return current() ? Result<void>::Success() : stale();
    }
}  // namespace Horo::Application
