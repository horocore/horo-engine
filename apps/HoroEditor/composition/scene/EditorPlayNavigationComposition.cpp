#include "EditorProjectSceneHostOwner.h"
#include "Horo/AI/EnvironmentQueryNavigation.h"
#include "Horo/Application/ProjectCompatibility.h"
#include "Horo/Platform/NativeProjectReadFiles.h"
#include "Horo/Scene/CookedSceneDefinition.h"

namespace Horo::Application::Internal::EditorProjectSceneDetail {
    /** @copydoc ProjectPlaySceneHost::QueueNavigationRebuild */
    Result<void> ProjectPlaySceneHost::QueueNavigationRebuild(ProjectSceneNavigationRebuildCommand command) {
        if (!navigation_)
            return Result<void>::Failure(MakeError(Navigation::NavigationErrors::CapabilityUnavailable));
        auto queued = QueueProjectSceneNavigationRebuild(*navigation_, std::move(command));
        if (queued.HasValue())
            navigationRebuildError_.reset();
        return queued;
    }

    /** @copydoc ProjectPlaySceneHost::AdvanceNavigationRebuild */
    void ProjectPlaySceneHost::AdvanceNavigationRebuild(const CancellationToken &cancellation) {
        if (!navigation_)
            return;
        auto committed = CommitProjectSceneNavigationRebuild(*navigation_, cancellation);
        if (committed.HasError())
            navigationRebuildError_ = std::move(committed).ErrorValue();
    }

    /** @brief Reads the configured Navigation registry for only the exact selected entity generation. */
    std::optional<Editor::EditorPlayAgentNavigation> ProjectPlaySceneHost::ReadAgentNavigation(const Runtime::EntityRef owner) const {
        if (!navigation_)
            return std::nullopt;
        const auto binding = navigation_->agents.ActiveBinding();
        if (binding.HasError() || binding.Value().scene.Value() != owner.runtime.value)
            return std::nullopt;
        const auto handle = navigation_->agents.FindOwner({binding.Value().scene, owner.entity.index, owner.entity.generation});
        if (!handle)
            return std::nullopt;
        const auto record = navigation_->agents.Find(*handle);
        if (record.HasError())
            return std::nullopt;
        return Editor::EditorPlayAgentNavigation{record.Value().profile.Value(), record.Value().filter.Value(), record.Value().enabled};
    }

    void ProjectPlaySceneHost::CommitQueryNavigation(const std::uint64_t tick) {
        queryNavigationPublication_.reset();
        if (!navigation_ || !navigationSelection_ || !navigation_->assets)
            return;
        const auto world = navigation_->assets->ActiveWorld();
        if (!world || world->State() != Navigation::NavigationWorldLifecycleState::Active)
            return;
        const auto active = world->ActiveDescriptor();
        if (active.HasError())
            return;
        const auto &identity = active.Value();
        const auto epoch = identity.topology.Value();
        // The cooked static provider seals obstacle, filter and coordinate revisions with its topology.
        const Navigation::NavigationOutcomeProvenance root{.snapshot = Navigation::NavigationSnapshotToken::Create(epoch).Value(),
                                                           .world = identity.world,
                                                           .topology = identity.topology,
                                                           .obstacleRevision = epoch,
                                                           .filterRevision = epoch,
                                                           .profileRevision = navigationSelection_->policy.Revision().Value(),
                                                           .originRevision = epoch};
        queryNavigationCallers_.front() = {Navigation::NavigationDynamicOwnerId::Create(identity.world.Value()).Value(),
                                           Navigation::NavigationDynamicOwnerGeneration::Create(identity.sceneGeneration.Value()).Value()};
        queryNavigationPublication_.emplace(identity, root, queryNavigationCallers_, tick);
        static_cast<void>(navigation_->coordinator.Commit(*queryNavigationPublication_));
    }

    std::optional<AI::QueryNavigationAccess> ProjectPlaySceneHost::ReadQueryNavigation(const Runtime::RuntimeSceneView &scene,
                                                                                       Runtime::EntityRef querier,
                                                                                       const std::uint64_t tick) const noexcept {
        if (!queryNavigationPublication_ || queryNavigationPublication_->tick != tick ||
            queryNavigationPublication_->activation.scene.Value() != scene.RuntimeId().value)
            return std::nullopt;
        try {
            const auto agent = ReadAgentNavigation(querier);
            if (!agent || !agent->enabled)
                return std::nullopt;
            const auto filter = Navigation::NavigationFilterId::Create(agent->filter);
            const auto world = navigation_->assets->ActiveWorld();
            if (filter.HasError() || !world || world->State() != Navigation::NavigationWorldLifecycleState::Active)
                return std::nullopt;
            const auto current = world->ActiveDescriptor();
            if (current.HasError() || current.Value() != queryNavigationPublication_->activation)
                return std::nullopt;
            return AI::QueryNavigationAccess{*world,
                                             navigation_->coordinator.ObservePathRequests(),
                                             *queryNavigationPublication_,
                                             queryNavigationCallers_.front(),
                                             filter.Value(),
                                             navigationSelection_->policy.MaximumQuery(),
                                             std::numeric_limits<std::uint64_t>::max()};
        } catch (const std::bad_alloc &) {
            return std::nullopt;
        }
    }

    namespace {
        /** @brief Re-encodes the active projection with the committed identity so unrelated live revisions cannot admit its topology. */
        [[nodiscard]] Result<std::vector<std::uint8_t>> EncodePlayProjection(const Runtime::RuntimeSceneDefinition &live,
                                                                             const Runtime::RuntimeSceneDefinition &committed) {
            using Bytes = Result<std::vector<std::uint8_t>>;
            Runtime::SceneDefinitionBuilder builder{committed.Id(), committed.Revision()};
            for (const auto &entity : live.Entities())
                builder.Add(entity);
            for (const auto &dependency : live.AssetDependencies())
                if (const auto required = builder.RequireAsset(dependency); required.HasError())
                    return Bytes::Failure(required.ErrorValue());
            for (const auto &trigger : live.TriggerVolumeEvidence())
                if (const auto required = builder.RequireTriggerVolume(trigger); required.HasError())
                    return Bytes::Failure(required.ErrorValue());
            const auto normalized = std::move(builder).Build();
            if (normalized.HasError())
                return Bytes::Failure(normalized.ErrorValue());
            return SceneCook::EncodeCookedSceneDefinition(normalized.Value());
        }

    }  // namespace

    /** @copydoc MatchCommittedPlayProjection */
    Result<void> MatchCommittedPlayProjection(const Runtime::RuntimeSceneDefinition &live, const Runtime::RuntimeSceneDefinition &committed,
                                              const ErrorCodeDescriptor &stale) {
        const auto encoded = EncodePlayProjection(live, committed);
        if (encoded.HasError())
            return Result<void>::Failure(encoded.ErrorValue());
        const auto expected = SceneCook::EncodeCookedSceneDefinition(committed);
        if (expected.HasError())
            return Result<void>::Failure(expected.ErrorValue());
        if (encoded.Value() != expected.Value())
            return Result<void>::Failure(MakeError(stale, "The active Play Scene differs from the selected committed Scene."));
        return Result<void>::Success();
    }

    namespace {
        using PreviewNavigation = Editor::EnvironmentQueryPreviewNavigation;
        using PathSamples = Result<std::vector<AI::QueryTestSample>>;
        using SurfaceSamples = Result<PreviewNavigation::SurfaceSamples>;

        /** @brief Keeps surface sampling and path tests on one isolated, immutable Navigation backend. */
        struct NavigationPreviewPaths final {
            std::shared_ptr<const Navigation::INavigationQueryBackend> backend;
            Navigation::NavigationPathPublication publication;
            Navigation::NavigationPathRequest path;
            Math::WorldCoordinate64 start;
            AI::QueryStageId stage;

            PathSamples operator()(std::span<const Math::WorldCoordinate64> points, const CancellationToken &cancel) const {
                if (cancel.IsCancellationRequested())
                    return PathSamples::Failure(MakeError(Navigation::NavigationErrors::QueryCancelled));
                if (points.size() > PreviewNavigation::MaximumPaths)
                    return PathSamples::Failure(MakeError(Navigation::NavigationErrors::CapacityExceeded));
                std::vector<AI::QueryTestSample> samples;
                samples.reserve(points.size());
                for (const auto &point : points) {
                    const auto sample = AI::EvaluateBuiltinPointNavigationPath(*backend, path, stage, start, point, cancel);
                    if (sample.HasError())
                        return PathSamples::Failure(sample.ErrorValue());
                    samples.push_back(sample.Value());
                }
                return PathSamples::Success(std::move(samples));
            }

            SurfaceSamples Sample(AI::QueryNavigationSurfaceSettings settings, AI::QueryGeneratorProvenance generator, bool includePaths,
                                  const CancellationToken &cancel) const {
                using namespace Navigation;
                const auto capabilities = backend->Capabilities();
                const auto quality = static_cast<std::size_t>(path.requirement.quality);
                constexpr auto kind = static_cast<std::size_t>(NavigationQueryKind::SamplePosition);
                if (quality >= static_cast<std::size_t>(NavigationQualityLevel::Count) ||
                    capabilities.querySupport[kind][quality] != NavigationSupport::Available)
                    return SurfaceSamples::Failure(MakeError(NavigationErrors::OperationUnsupported));
                auto limits = capabilities.queryLimits[kind][quality];
                const float radius = static_cast<float>(settings.radiusMillimeters) / 1000.0F;
                if (radius <= 0 || radius > limits.maximumSearchDistanceMeters || settings.maximumCandidates == 0 ||
                    settings.maximumCandidates > limits.maximumResultPoints)
                    return SurfaceSamples::Failure(MakeError(NavigationErrors::QueryLimitExceeded));
                limits.maximumResultPoints = settings.maximumCandidates;
                const auto axes = start.Millimeters();
                const Math::Vec3 center{static_cast<float>(static_cast<double>(axes[0]) / 1000.0),
                                        static_cast<float>(static_cast<double>(axes[1]) / 1000.0),
                                        static_cast<float>(static_cast<double>(axes[2]) / 1000.0)};
                const auto sampled = backend->SamplePosition({path.world,
                                                              path.topology,
                                                              center,
                                                              radius,
                                                              {NavigationQueryKind::SamplePosition, path.requirement.quality, limits}},
                                                             cancel);
                if (cancel.IsCancellationRequested())
                    return SurfaceSamples::Failure(MakeError(NavigationErrors::QueryCancelled));
                PreviewNavigation::SurfaceSamples output;
                if (includePaths)
                    output.paths = *this;
                if (sampled.HasError()) {
                    if (sampled.ErrorValue().code.Value() == NavigationErrors::NoNavigationData.code.Value())
                        return SurfaceSamples::Success(std::move(output));
                    return SurfaceSamples::Failure(sampled.ErrorValue());
                }
                generator.revision = publication.source.snapshot.Value();
                std::vector<AI::QueryGeneratedItem> items(settings.maximumCandidates);
                const auto generated = AI::GenerateQueryNavigationSurface({sampled.Value(), publication.source, {}}, publication,
                                                                          {generator, settings.maximumCandidates, items});
                if (generated.HasError())
                    return SurfaceSamples::Failure(generated.ErrorValue());
                const auto points = std::span{items}.first(generated.Value().itemCount);
                output.points.reserve(points.size());
                for (const auto &point : points)
                    output.points.push_back(std::get<Math::WorldCoordinate64>(point));
                output.invalidCoordinates = generated.Value().invalidCoordinateCount;
                return SurfaceSamples::Success(std::move(output));
            }
        };

        struct NavigationPreviewBatch final {
            std::filesystem::path root;
            Assets::AssetRegistrySnapshot registry;
            std::shared_ptr<const CommittedSceneAssets> assets;
            Runtime::RuntimeSceneDefinition definition;
            Assets::AssetId scene;
            Assets::AssetCookTargetId target;
            Navigation::NavigationWorldActivationDescriptor identity;
            Runtime::NavigationAgentComponent agent;
            Math::WorldCoordinate64 start;
            AI::QueryStageId stage;
            JobSystem &jobs;

            Result<std::shared_ptr<const ProjectSceneNavigationSelection>> Select(const CancellationToken &cancellation) const {
                using Selection = Result<std::shared_ptr<const ProjectSceneNavigationSelection>>;
                const auto metadata = LoadProjectMetadata(root);
                if (metadata.HasError())
                    return Selection::Failure(metadata.ErrorValue());
                const auto files = Platform::CreateNativeProjectReadFiles(root, metadata.Value().projectId, 1);
                if (files.HasError())
                    return Selection::Failure(files.ErrorValue());
                const Platform::ProjectReadContext context{.projectIdentity = metadata.Value().projectId,
                                                           .projectGeneration = 1,
                                                           .cancellation = cancellation,
                                                           .deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30}};
                return CaptureProjectSceneNavigation({*files.Value(), context, registry, definition, scene, target, jobs});
            }

            Result<NavigationPreviewPaths> Prepare(const CancellationToken &cancel) const {
                using Prepared = Result<NavigationPreviewPaths>;
                if (cancel.IsCancellationRequested())
                    return Prepared::Failure(MakeError(Navigation::NavigationErrors::QueryCancelled));
                const auto selected = Select(cancel);
                if (selected.HasError())
                    return Prepared::Failure(selected.ErrorValue());
                const auto &selection = *selected.Value();
                if (agent.profile != selection.profile)
                    return Prepared::Failure(MakeError(Navigation::NavigationErrors::AgentDescriptorInvalid));
                auto backend = PrepareProjectNavigationPreviewBackend(selection, {registry, assets->SceneProvider()}, identity, cancel);
                if (backend.HasError())
                    return Prepared::Failure(std::move(backend).ErrorValue());
                const Navigation::NavigationPathRequest path{.world = identity.world,
                                                             .topology = identity.topology,
                                                             .filter = agent.filter,
                                                             .requirement = selection.policy.MaximumQuery()};
                // This sealed preview backend contains one committed static topology and no live callers.
                const auto revision = identity.topology.Value();
                const Navigation::NavigationOutcomeProvenance provenance{.snapshot =
                                                                             Navigation::NavigationSnapshotToken::Create(revision).Value(),
                                                                         .world = identity.world,
                                                                         .topology = identity.topology,
                                                                         .obstacleRevision = revision,
                                                                         .filterRevision = revision,
                                                                         .profileRevision = selection.policy.Revision().Value(),
                                                                         .originRevision = revision};
                return Prepared::Success({std::move(backend).Value(), {identity, provenance, {}}, path, start, stage});
            }

            PathSamples Evaluate(std::span<const Math::WorldCoordinate64> points, const CancellationToken &cancel) const {
                if (cancel.IsCancellationRequested())
                    return PathSamples::Failure(MakeError(Navigation::NavigationErrors::QueryCancelled));
                if (points.size() > PreviewNavigation::MaximumPaths)
                    return PathSamples::Failure(MakeError(Navigation::NavigationErrors::CapacityExceeded));
                if (points.empty())
                    return PathSamples::Success({});
                const auto prepared = Prepare(cancel);
                return prepared.HasValue() ? prepared.Value()(points, cancel) : PathSamples::Failure(prepared.ErrorValue());
            }
        };
    }  // namespace

    Result<Editor::EnvironmentQueryPreviewNavigation::Captured> ProjectPlaySceneHost::CapturePreviewNavigation(
        const std::filesystem::path &previewRoot, const std::optional<SceneCookSelection> &cook, JobSystem &jobs,
        const Editor::EnvironmentQueryPreviewNavigationRequest &request) const {
        using Captured = Result<Editor::EnvironmentQueryPreviewNavigation::Captured>;
        if (!cook || !resources_.assets_)
            return Captured::Failure(MakeError(Navigation::NavigationErrors::NoNavigationData));
        std::error_code error;
        if (!std::filesystem::equivalent(previewRoot, request.root, error) || error)
            return Captured::Failure(MakeError(Navigation::NavigationErrors::StaleSnapshot));
        if (request.scene.RuntimeId().value >= Editor::EditorPrefabStageNamespace)
            return Captured::Failure(
                MakeError(Navigation::NavigationErrors::StaleSnapshot, "Navigation preview requires an ordinary Editor authoring Scene."));
        if (!request.scene.IsCurrent() || request.scene.DefinitionId() != request.definition.Id() ||
            request.scene.DefinitionRevision() != request.definition.Revision())
            return Captured::Failure(MakeError(Navigation::NavigationErrors::StaleSnapshot));
        const auto owner = request.scene.Get(request.querier);
        if (owner.HasError())
            return Captured::Failure(owner.ErrorValue());
        const auto &agent = owner.Value().components->navigationAgent;
        if (!agent || !agent->enabled || agent->movementCapability != Navigation::NavigationAgentMovementCapability::Grounded)
            return Captured::Failure(MakeError(Navigation::NavigationErrors::AgentDescriptorInvalid));
        auto committed = resources_.assets_->DecodeScene(request.sceneAsset);
        if (committed.HasError())
            return Captured::Failure(committed.ErrorValue());
        const auto matched =
            MatchCommittedPlayProjection(request.definition, committed.Value(), Navigation::NavigationErrors::StaleSnapshot);
        if (matched.HasError())
            return Captured::Failure(matched.ErrorValue());

        const auto id = request.scene.RuntimeId().value;
        const Navigation::NavigationWorldActivationDescriptor identity{Navigation::NavigationSceneRuntimeId::Create(id).Value(),
                                                                       Navigation::NavigationSceneGeneration::Create(id).Value(),
                                                                       Navigation::NavigationWorldId::Create(id).Value(),
                                                                       Navigation::NavigationGeneration::Create(id).Value()};
        const auto batch = std::make_shared<const NavigationPreviewBatch>(
            NavigationPreviewBatch{previewRoot, resources_.registry_.Snapshot(), resources_.assets_, std::move(committed).Value(),
                                   request.sceneAsset, cook->target, identity, *agent, request.start, request.stage, jobs});
        return Captured::Success({.paths =
                                      [batch](std::span<const Math::WorldCoordinate64> points, const CancellationToken &cancel) {
            return batch->Evaluate(points, cancel);
        },
                                  .surface = [batch](AI::QueryNavigationSurfaceSettings settings, AI::QueryGeneratorProvenance generator,
                                                     bool includePaths, const CancellationToken &cancel) {
            const auto prepared = batch->Prepare(cancel);
            return prepared.HasValue() ? prepared.Value().Sample(settings, generator, includePaths, cancel)
                                       : SurfaceSamples::Failure(prepared.ErrorValue());
        }});
    }

    /** @copydoc ProjectPlaySceneHost::PrepareNavigation */
    Result<void> ProjectPlaySceneHost::PrepareNavigation(const std::filesystem::path &root, JobSystem &jobs,
                                                         const EditorProjectScenePolicy &policy,
                                                         const Runtime::RuntimeSceneDefinition *definition) {
        if (!policy.playNavigationScene)
            return Result<void>::Success();
        if (!definition || !policy.cooked || !resources_.assets_ || identity_.value < Editor::EditorFirstPlayScene.value)
            return Result<void>::Failure(
                MakeError(Navigation::NavigationErrors::NoNavigationData, "Editor Navigation requires a committed Play Scene selection."));
        const auto selected = resources_.assets_->DecodeScene(*policy.playNavigationScene);
        if (selected.HasError())
            return Result<void>::Failure(selected.ErrorValue());
        if (const auto matched = MatchCommittedPlayProjection(*definition, selected.Value(), Navigation::NavigationErrors::StaleSnapshot);
            matched.HasError())
            return matched;
        return PrepareCommittedNavigation(root, jobs, policy, selected.Value());
    }

    /** @copydoc ProjectPlaySceneHost::PrepareCommittedNavigation */
    Result<void> ProjectPlaySceneHost::PrepareCommittedNavigation(const std::filesystem::path &root, JobSystem &jobs,
                                                                  const EditorProjectScenePolicy &policy,
                                                                  const Runtime::RuntimeSceneDefinition &committed) {
        const auto metadata = LoadProjectMetadata(root);
        if (metadata.HasError())
            return Result<void>::Failure(metadata.ErrorValue());
        const auto files = Platform::CreateNativeProjectReadFiles(root, metadata.Value().projectId, 1);
        if (files.HasError())
            return Result<void>::Failure(files.ErrorValue());
        const Platform::ProjectReadContext context{.projectIdentity = metadata.Value().projectId,
                                                   .projectGeneration = 1,
                                                   .deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30}};
        const auto captured = CaptureProjectSceneNavigation({*files.Value(), context, resources_.registry_.Snapshot(), committed,
                                                             *policy.playNavigationScene, policy.cooked->target, jobs});
        if (captured.HasError())
            return Result<void>::Failure(captured.ErrorValue());
        auto navigation = CreateProjectSceneNavigationWorld(*captured.Value());
        if (navigation.HasError())
            return Result<void>::Failure(navigation.ErrorValue());
        navigation_ = std::move(navigation).Value();
        navigationSelection_ = captured.Value();
        const bool streamCoverage = mountedWorld_ && mountedWorld_->HasLiveNavigationContent();
        if (auto registered = RegisterProjectSceneNavigation(*scenes_, *navigation_, navigationSelection_, streamCoverage,
                                                             policy.playNavigationRuntimeRebuild);
            registered.HasError())
            return registered;
        if (streamCoverage)
            return BindMountedWorldNavigation(*mountedWorld_, *navigation_, navigationSelection_);
        return Result<void>::Success();
    }
}  // namespace Horo::Application::Internal::EditorProjectSceneDetail
