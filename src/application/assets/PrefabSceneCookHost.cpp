#include "Horo/Application/PrefabProjectSettings.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Editor/ProjectMutation.h"
#include "Horo/Foundation/ImmutableFileStorage.h"
#include "PrefabSceneCookState.h"

#include <algorithm>
#include <format>

namespace Horo::Application {
    namespace {
        /** @brief Selects resources and explicit template roots without changing captured source closure or revision authority. */
        Result<Assets::AssetRegistrySnapshot> SelectRuntimeRecords(const Assets::AssetCookInputSnapshot &inputs,
                                                                   const std::span<const Assets::AssetId> runtimeRoots) {
            std::vector<Assets::AssetRecord> runtimeRecords;
            for (const auto &record : inputs.Registry().Records()) {
                if (record.type.Value() != "core.prefab" || std::ranges::find(runtimeRoots, record.id) != runtimeRoots.end())
                    runtimeRecords.push_back(record);
            }
            Assets::AssetRegistry selected;
            if (selected.Publish(std::move(runtimeRecords)).status != Assets::AssetRegistryBuildStatus::Complete)
                return Result<Assets::AssetRegistrySnapshot>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
            return Result<Assets::AssetRegistrySnapshot>::Success(selected.Snapshot());
        }

        /** @brief Borrows capture authorities only during the joined cook; rechecks the live registry and host before publication. */
        Result<void> ValidateCurrentHost(const PrefabSceneCookRequest &request, const Assets::AssetRegistry &registry,
                                         const ProjectCompatibilityInspector &compatibility, const PrefabCookDetail::HostCapture &capture,
                                         const CancellationToken &cancellation, const Release::ReleaseExecutionPlan *releasePlan,
                                         const Assets::AssetRegistryRevision capturedRevision) {
            if (cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            if (registry.Snapshot().Revision() != capturedRevision)
                return Result<void>::Failure(MakeError(PrefabSceneCookErrors::Stale));
            if (auto verified = PrefabCookDetail::VerifyHost(request, capture, compatibility, releasePlan); verified.HasError())
                return verified;
            return request.assets.validateHostInputs ? request.assets.validateHostInputs() : Result<void>::Success();
        }

        /** @brief Pin bounded cook inputs before the first progress callback can change the caller's request. */
        Result<PrefabSceneCookRequest> CaptureCookRequest(const PrefabSceneCookRequest &request, bool hasCatalog,
                                                          const CancellationToken &cancellation) {
            if (cancellation.IsCancellationRequested())
                return Result<PrefabSceneCookRequest>::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            if (!request.assets.target.IsValid())
                return Result<PrefabSceneCookRequest>::Failure(MakeError(AssetCookTargetErrors::Invalid));
            if (!hasCatalog || !request.assets.publicationFiles || !request.assets.newPublicationOperationId ||
                request.runtimePrefabRoots.size() > request.assets.limits.maximumAssets)
                return Result<PrefabSceneCookRequest>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
            if (const auto limits = Prefab::PrefabLimitProfile::Create(request.prefabPolicy); limits.HasError())
                return Result<PrefabSceneCookRequest>::Failure(limits.ErrorValue());
            return Result<PrefabSceneCookRequest>::Success(request);
        }
    }  // namespace

    /** @brief Owns redacted prefab preparation evidence until the same activity transfers to AssetCook. */
    class PrefabSceneCookHost::PreparationDiagnostics final {
    public:
        explicit PreparationDiagnostics(Assets::AssetCookActivity activity) : activity_(std::move(activity)) {}

        void Stage(const std::string_view phase, const float progress) {
            phase_ = phase;
            activity_.Update(std::string{phase}, {}, progress);
        }

        void Fail(const Error &error) noexcept {
            if (transferred_)
                return;
            const bool cancelled =
                IsJobCancelled(error) ||
                ErrorChainContains(error, Assets::CookErrors::Cancelled.domain, Assets::CookErrors::Cancelled.code) ||
                ErrorChainContains(error, PrefabSceneCookErrors::Cancelled.domain, PrefabSceneCookErrors::Cancelled.code) ||
                ErrorChainContains(error, Prefab::PrefabErrors::Cancelled.domain, Prefab::PrefabErrors::Cancelled.code) ||
                ErrorChainContains(error, FileStorageErrors::Cancelled.domain, FileStorageErrors::Cancelled.code);
            const std::string_view summary = cancelled ? "Prefab cook preparation cancelled" : "Prefab cook preparation failed";
            try {
                // Producer messages and native paths may include machine-local data. Project-relative registry identity is safe.
                activity_.FailPreparation({.code = error.code,
                                           .domain = error.domain,
                                           .severity = error.severity,
                                           .message = std::string{summary}},
                                          {.timestampUtc = std::chrono::system_clock::now(),
                                           .severity = cancelled ? DiagnosticSeverity::Warning : DiagnosticSeverity::Error,
                                           .result = cancelled ? BuildOutputResult::Cancelled : BuildOutputResult::Failed,
                                           .stage = std::string{phase_},
                                           .code = DiagnosticCode{error.code.Value()},
                                           .message = failedSource ? std::format("{} [{}] {}", summary, failedSource->id.ToString(),
                                                                                 failedSource->sourcePath.String())
                                                                   : std::string{summary}});
            } catch (...) {
                // The activity's destructor still releases the admission after projection allocation failure.
            }
        }

        Assets::AssetCookActivity Transfer() noexcept {
            transferred_ = true;
            return std::move(activity_);
        }

        std::optional<Assets::AssetRecord> failedSource;

    private:
        Assets::AssetCookActivity activity_;
        std::string_view phase_{"prefab.preflight"};
        bool transferred_{};
    };

    /** @copydoc PrefabSceneCookHost::PrefabSceneCookHost */
    PrefabSceneCookHost::PrefabSceneCookHost(JobSystem &jobs, std::shared_ptr<const Assets::CookerCatalogSnapshot> catalog,
                                             const Assets::AssetRegistry &registry, const ProjectCompatibilityInspector &compatibility,
                                             Editor::ProjectMutationCoordinator &mutations,
                                             const Editor::ProjectMigrationTransactionService &migrations)
        : jobs_(jobs), catalog_(std::move(catalog)), registry_(registry), compatibility_(compatibility), mutations_(mutations),
          migrations_(migrations), expansion_(jobs) {}

    /** @copydoc PrefabSceneCookHost::~PrefabSceneCookHost */
    PrefabSceneCookHost::~PrefabSceneCookHost() {
        static_cast<void>(expansion_.Shutdown({WaitPolicy::MainThreadPumpAllowed, Duration::FromMilliseconds(30'000)}));
        // If interrupted, the expansion member retains and drains the exact owned attempt before
        // destruction can release host authorities. No worker captures those authorities.
    }

    /** @copydoc PrefabSceneCookHost::Cook */
    Result<Assets::AssetCookReport> PrefabSceneCookHost::Cook(const PrefabSceneCookRequest &request,
                                                              const CancellationToken &cancellation) {
        Prefab::PrefabMetricOperation observation{request.metrics, Prefab::PrefabMetricPhase::Cook};
        auto result = CookImpl(request, cancellation, nullptr);
        if (result.HasError()) {
            if (result.ErrorValue().domain.Value() == PrefabSceneCookErrors::Cancelled.domain.Value() &&
                result.ErrorValue().code.Value() == PrefabSceneCookErrors::Cancelled.code.Value())
                observation.Complete(Prefab::PrefabMetricOutcome::Cancelled);
            else
                observation.Fail(result.ErrorValue());
        } else
            observation.Complete();
        return result;
    }

    /** @copydoc PrefabSceneCookHost::CookImpl */
    Result<Assets::AssetCookReport> PrefabSceneCookHost::CookImpl(const PrefabSceneCookRequest &request,
                                                                  const CancellationToken cancellation,
                                                                  const Release::ReleaseExecutionPlan *releasePlan) {
        auto *const failedSource = request.failedSource;
        if (failedSource)
            failedSource->reset();
        auto captured = CaptureCookRequest(request, catalog_ != nullptr, cancellation);
        auto activity = Assets::AssetCookActivity::Begin(request.assets, cancellation, "Cook prefabs and scenes", "prefab.preflight");
        if (activity.HasError())
            return Result<Assets::AssetCookReport>::Failure(activity.ErrorValue());
        PreparationDiagnostics diagnostics{std::move(activity).Value()};
        auto result = [&]() -> Result<Assets::AssetCookReport> {
            if (cancellation.IsCancellationRequested())
                return Result<Assets::AssetCookReport>::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            if (captured.HasError())
                return Result<Assets::AssetCookReport>::Failure(captured.ErrorValue());
            auto effective = std::move(captured).Value();
            auto attempt = effective.assets.newPublicationOperationId();
            if (attempt.HasError())
                return Result<Assets::AssetCookReport>::Failure(attempt.ErrorValue());
            if (cancellation.IsCancellationRequested())
                return Result<Assets::AssetCookReport>::Failure(MakeError(PrefabSceneCookErrors::Cancelled));
            auto projectLease =
                mutations_.TryAcquire({effective.assets.sourceRoot, Editor::ProjectMutationOwner::Asset, attempt.Value().ToString()});
            if (projectLease.HasError())
                return Result<Assets::AssetCookReport>::Failure(projectLease.ErrorValue());
            const auto settings = LoadPrefabProjectSettings(effective.assets.sourceRoot);
            if (settings.HasError())
                return Result<Assets::AssetCookReport>::Failure(settings.ErrorValue());
            auto values = PrefabPolicyFieldValues(effective.prefabPolicy);
            const auto projectValues = PrefabPolicyFieldValues(settings.Value().settings->Limits().Policy());
            for (std::size_t index = 0; index < values.size(); ++index)
                values[index] = std::min(values[index], projectValues[index]);
            const auto validated = ValidatePrefabPolicyValues(values);
            if (!validated.profile)
                return Result<Assets::AssetCookReport>::Failure(MakeError(Prefab::PrefabErrors::LimitProfileInvalid));
            effective.prefabPolicy = validated.profile->Policy();
            return CookWithProjectLease(effective, *validated.profile, settings.Value().identity, cancellation, releasePlan, diagnostics,
                                        std::move(projectLease).Value());
        }();
        if (result.HasError()) {
            diagnostics.Fail(result.ErrorValue());
            if (failedSource && diagnostics.failedSource)
                *failedSource = std::move(diagnostics.failedSource);
        }
        return result;
    }

    /** @copydoc PrefabSceneCookHost::CookWithProjectLease */
    Result<Assets::AssetCookReport> PrefabSceneCookHost::CookWithProjectLease(
        const PrefabSceneCookRequest &request, const Prefab::PrefabLimitProfile &limits,
        const Assets::AssetSourceIdentity &settingsIdentity, const CancellationToken &cancellation,
        const Release::ReleaseExecutionPlan *releasePlan, PreparationDiagnostics &diagnostics, Editor::ProjectMutationLease) {
        if (const auto recovery = migrations_.InspectPendingRecovery(request.assets.sourceRoot);
            recovery.action != Editor::MigrationRecoveryAction::None)
            return Result<Assets::AssetCookReport>::Failure(recovery.diagnostic.value_or(MakeError(PrefabSceneCookErrors::Invalid)));
        auto host = PrefabCookDetail::CaptureHost(request, compatibility_, releasePlan);
        if (host.HasError())
            return Result<Assets::AssetCookReport>::Failure(host.ErrorValue());
        // A relaxed replacement can still admit the old limits while changing the cache identity.
        if (host.Value().prefabSettings != settingsIdentity)
            return Result<Assets::AssetCookReport>::Failure(MakeError(PrefabSceneCookErrors::Stale));
        diagnostics.Stage("prefab.capture_sources", 0.05F);
        auto captured = Assets::AssetCookInputSnapshot::Capture(request.assets.sourceRoot, registry_.Snapshot(), request.assets.limits,
                                                                request.maximumCapturedBytes, cancellation);
        if (captured.HasError())
            return Result<Assets::AssetCookReport>::Failure(captured.ErrorValue());
        auto inputs = std::make_shared<const Assets::AssetCookInputSnapshot>(std::move(captured).Value());
        const auto capturedRevision = inputs->Registry().Revision();
        // Each cook owns a detached source session. Replacement drains any interrupted previous
        // operation before this session can admit work; source closure precedes asset publication.
        const JoinOptions sourceJoin{WaitPolicy::MainThreadPumpAllowed, Duration::FromMilliseconds(30'000)};
        if (auto replaced = expansion_.ReplaceScene(sourceJoin); replaced.HasError())
            return Result<Assets::AssetCookReport>::Failure(replaced.ErrorValue());
        diagnostics.Stage("prefab.validate_sources", 0.1F);
        auto composed = PrefabCookDetail::PrepareCatalog(request, host.Value(), *inputs, limits, *catalog_, cancellation, expansion_,
                                                         diagnostics.failedSource);
        if (auto closed = expansion_.CloseDocument(sourceJoin); closed.HasError())
            return Result<Assets::AssetCookReport>::Failure(closed.ErrorValue());
        if (composed.HasError())
            return Result<Assets::AssetCookReport>::Failure(composed.ErrorValue());
        auto selected = SelectRuntimeRecords(*inputs, request.runtimePrefabRoots);
        if (selected.HasError())
            return Result<Assets::AssetCookReport>::Failure(selected.ErrorValue());
        Assets::AssetCookRequest cook = request.assets;
        cook.registry = std::move(selected).Value();
        cook.pinnedInputs = inputs;
        cook.keyProjection = composed.Value().keyProjection;
        cook.dependentPhase = composed.Value().templates;
        // Capture references are synchronous: AssetCook joins all accepted work before returning, and the owned project lease outlives it.
        cook.validateHostInputs = [this, &request, &host, &cancellation, releasePlan, capturedRevision] {
            return ValidateCurrentHost(request, registry_, compatibility_, host.Value(), cancellation, releasePlan, capturedRevision);
        };
        Assets::AssetCookService operation{jobs_, composed.Value().catalog};
        return operation.CookPrepared(cook, diagnostics.Transfer());
    }

    /** @copydoc PrefabSceneCookHost::CookForRelease */
    Result<Release::ReleaseCookedPayload> PrefabSceneCookHost::CookForRelease(const Release::ReleaseExecutionPlan &plan,
                                                                              Release::IReleasePreflightFactsProvider &facts,
                                                                              const PrefabSceneCookRequest &request,
                                                                              const CancellationToken &cancellation) {
        if (request.assets.sourceRoot != plan.ProjectRoot())
            return Result<Release::ReleaseCookedPayload>::Failure(MakeError(PrefabSceneCookErrors::Invalid));
        PrefabSceneCookRequest releaseRequest = request;
        releaseRequest.assets.validateHostInputs = [&plan, &facts, validate = std::move(releaseRequest.assets.validateHostInputs)] {
            auto current = facts.Capture(plan);
            if (current.HasError())
                return Result<void>::Failure(current.ErrorValue());
            if (!Release::ValidateReleaseInputFreeze(plan, current.Value()).empty())
                return Result<void>::Failure(MakeError(PrefabSceneCookErrors::Stale));
            return validate ? validate() : Result<void>::Success();
        };
        auto cooked = CookImpl(releaseRequest, cancellation, &plan);
        if (cooked.HasError())
            return Result<Release::ReleaseCookedPayload>::Failure(cooked.ErrorValue());
        const auto &generation = cooked.Value().generation;
        return Result<Release::ReleaseCookedPayload>::Success({generation.generationRoot, generation.manifestDigest});
    }
}  // namespace Horo::Application
