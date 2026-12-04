#include "../EditorWorkspaceController.h"
#include "editor/screens/workspace/gameplay/EditorWorkspaceGameplayToolingState.h"
#include "Horo/Editor/WorkspacePanelHost.h"
#include "editor/screens/workspace/scene/EditorWorkspaceSceneDocumentState.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "editor/screens/workspace/EditorWorkspaceViewCommandData.h"
#include "../commands/EditorBuildCommandEndpoint.h"
#include "../commands/EditorTestCommandEndpoint.h"
#include "EditorSourcePresentation.h"
#include "EditorSourceReviewCommands.h"
#include "EditorWorkspaceSourceState.h"
#include "SourceWorkspacePresentation.h"
#include "Horo/Application/GameplayBuildService.h"
#include "Horo/Application/GameplayTestService.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "editor/language/LanguageResult.h"

#include <algorithm>
#include <limits>

namespace Horo::Editor {
    namespace {
        const ErrorCodeDescriptor BuildAwaitingPlay{
            .domain = ErrorDomainId{"editor.gameplay"},
            .code = ErrorCode{"play_waits_for_build"},
            .defaultSeverity = ErrorSeverity::Info,
            .summary = "Play still owns a pending gameplay build result.",
        };

        using Validation = Proposals::SourceReviewValidation;

        /** @brief Projects rejection of captured evidence independently from a compiler or test failure. */
        bool StaleValidation(const Error &error) {
            const auto matches = [&error](const ErrorCodeDescriptor &descriptor) {
                return ErrorChainContains(error, descriptor.domain, descriptor.code);
            };
            static const ErrorDomainId TestDomain{"gameplay.test"};
            static const ErrorCode TestInputsStale{"build_inputs_stale"};
            static const ErrorDomainId BuildDomain{"horo.application.gameplay_build"};
            static const ErrorCode BuildInputsStale{"validation_inputs_changed"};
            return matches(Proposals::Errors::StaleBase) || matches(SourceDocumentErrors::Stale) ||
                   matches(SourceDocumentErrors::SaveConflict) || ErrorChainContains(error, TestDomain, TestInputsStale) ||
                   ErrorChainContains(error, BuildDomain, BuildInputsStale);
        }

        /** @brief Converts exact native build state to the panel's small presentation state. */
        Validation BuildValidationState(const std::optional<Application::GameplayBuildSnapshot> &build) {
            using enum Application::GameplayBuildState;
            if (!build || (build->error && StaleValidation(*build->error)))
                return Validation::Stale;
            switch (build->state) {
                case Succeeded:
                    return Validation::BuildPassed;
                case Cancelled:
                case Failed:
                case TimedOut:
                    return Validation::BuildFailed;
                default:
                    return Validation::Building;
            }
        }

        /** @brief Converts exact native test state to the panel's small presentation state. */
        Validation TestValidationState(const std::optional<Application::GameplayTestSnapshot> &test) {
            if (!test || (test->error && StaleValidation(*test->error)))
                return Validation::Stale;
            switch (test->state) {
                case OperationState::Succeeded:
                    return Validation::TestsPassed;
                case OperationState::Failed:
                case OperationState::Cancelled:
                    return Validation::TestsFailed;
                default:
                    return Validation::Testing;
            }
        }
    }  // namespace

    /** @copydoc EditorWorkspaceController::QueueSourceReviewUndo */
    bool EditorWorkspaceController::QueueSourceReviewUndo(const CancellationToken &lifetime,
                                                          EditorWorkspaceViewCommandData &command) const {
        return Horo::Editor::QueueSourceReviewUndo(m_sourceState->transactions, lifetime, command);
    }

    /** @copydoc EditorWorkspaceController::ReadSourceReviewStatus */
    Proposals::SourceTransactionStatus EditorWorkspaceController::ReadSourceReviewStatus() const {
        auto status = m_sourceState->transactions.Status();
        if (!status.audit || status.feedback == Proposals::SourceTransactionFeedback::Preparing || !m_gameplayTooling->builds || !m_durableFiles ||
            m_gameplayTooling->buildEnvironment.gameplaySdkPackage.empty())
            return status;
        if (status.disposition == Proposals::SourceReviewDisposition::Applied) {
            status.validation = Validation::SaveRequired;
            return status;
        }
        const auto &validation = m_sourceState->validation;
        const bool sameRun = validation && validation->evidence->audit == status.audit;
        if (status.disposition != Proposals::SourceReviewDisposition::Saved) {
            if (sameRun)
                status.validation = Validation::Stale;
            return status;
        }
        status.validation = Validation::Ready;
        if (!sameRun)
            return status;
        const auto &run = *validation;
        if (!std::ranges::all_of(run.evidence->sources, &SourceDocumentSnapshot::IsCurrent)) {
            status.validation = Validation::Stale;
            return status;
        }
        if (run.test)
            status.validation = TestValidationState(m_gameplayTooling->tests->Query(*run.test));
        else if (run.refused != Validation::Unavailable)
            status.validation = run.refused;
        else
            status.validation = BuildValidationState(m_gameplayTooling->builds->Query(*run.build));
        status.canRunTests = m_gameplayTooling->tests && !m_gameplayTooling->testEnvironment.ctest.empty() &&
                             (status.validation == Validation::BuildPassed || status.validation == Validation::TestsFailed);
        return status;
    }

    /** @copydoc EditorWorkspaceController::RunSourceReviewValidation */
    void EditorWorkspaceController::RunSourceReviewValidation(const EditorWorkspaceViewCommandData &command) {
        using enum Validation;
        const auto status = ReadSourceReviewStatus();
        if (!status.audit || command.sourceReviewValidationAudit != status.audit || command.sourceReviewLifetime.IsCancellationRequested())
            return;
        const auto stop = [&command] {
            return command.sourceReviewLifetime.IsCancellationRequested();
        };
        if (command.command == EditorWorkspaceViewCommand::TestSourceReview) {
            if (status.canRunTests)
                StartSourceReviewTests(stop);
            return;
        }
        if ((status.validation == Ready || status.validation == BuildFailed) && !m_gameplayTooling->playAfterBuild)
            StartSourceReviewBuild(status.audit, stop);
    }

    /** @copydoc EditorWorkspaceController::StartSourceReviewBuild */
    void EditorWorkspaceController::StartSourceReviewBuild(const std::shared_ptr<const Proposals::SourceReviewAudit> &audit,
                                                           const std::function<bool()> &stop) {
        using enum Validation;
        RevokeSourceReviewValidation();
        auto captured = m_sourceState->transactions.CaptureSavedReview(SourceDocuments());
        auto &validation = m_sourceState->validation;
        if (captured.HasError()) {
            validation =
                SourceState::ValidationRun{.evidence = std::make_shared<const SavedSourceReview>(SavedSourceReview{.audit = audit}),
                                                   .refused = Stale};
            return;
        }
        auto evidence = std::make_shared<const SavedSourceReview>(std::move(captured).Value());
        auto request = MakeGameplayBuildRequest();
        request.validateSources = [evidence, root = request.projectRoot, files = m_durableFiles](const CancellationToken &cancel) {
            return evidence->VerifyDisk(root, *files, cancel);
        };
        const auto started = m_gameplayTooling->builds->StartIsolated(request, stop);
        const auto build = started.HasValue() ? std::optional{started.Value()} : std::nullopt;
        auto refusal = Unavailable;
        if (started.HasError())
            refusal = StaleValidation(started.ErrorValue()) ? Stale : BuildFailed;
        validation = SourceState::ValidationRun{std::move(evidence), std::move(request), build, {}, refusal};
    }

    /** @copydoc EditorWorkspaceController::StartSourceReviewTests */
    void EditorWorkspaceController::StartSourceReviewTests(const std::function<bool()> &stop) {
        using enum Validation;
        auto &run = *m_sourceState->validation;
        const auto build = m_gameplayTooling->builds->Query(*run.build);
        if (!build || build->state != Application::GameplayBuildState::Succeeded)
            return;
        if (const auto started = m_gameplayTooling->tests->StartForBuild({run.request, build->activeInputHash}, m_gameplayTooling->testEnvironment, stop);
            started.HasValue()) {
            run.test = started.Value();
            run.refused = Unavailable;
        } else {
            run.test.reset();
            run.refused = StaleValidation(started.ErrorValue()) ? Stale : TestsFailed;
        }
    }

    /** @copydoc EditorWorkspaceController::BindSourcePresentation */
    std::weak_ptr<const EditorSourceCommandEndpoint> EditorWorkspaceController::BindSourcePresentation(
        std::string project, const std::uint64_t authorizationRevision) {
        auto endpoint = std::make_shared<const EditorSourceCommandEndpoint>(
            EditorSourceCommandEndpoint{std::move(project), authorizationRevision, std::this_thread::get_id(),
                                        [this](const SourceDocumentId &path, std::optional<EditorSourceCommandPosition> position,
                                               const std::function<bool()> &stop) {
            return PresentSourceCommand(path, SourceCommandLocation(path, position), stop);
        }});
        m_sourceCommandEndpoint = std::move(endpoint);
        return m_sourceCommandEndpoint;
    }

    /** @copydoc EditorWorkspaceController::BindGameplayBuildCommands */
    std::weak_ptr<const EditorBuildCommandEndpoint> EditorWorkspaceController::BindGameplayBuildCommands(
        std::string project, const std::uint64_t authorizationRevision) {
        auto &tooling = *m_gameplayTooling;
        tooling.buildCommandEndpoint.reset();
        if (!tooling.builds || tooling.buildEnvironment.gameplaySdkPackage.empty())
            return {};
        if (tooling.commandBuildSession) {
            static_cast<void>(tooling.builds->RequestCancel(*tooling.commandBuildSession));
            tooling.commandBuildSession.reset();
        }
        tooling.buildCommandEndpoint = std::make_shared<const EditorBuildCommandEndpoint>(EditorBuildCommandEndpoint{
            .project = std::move(project),
            .authorizationRevision = authorizationRevision,
            .owner = std::this_thread::get_id(),
            .start = [this](const std::function<bool()> &stop) {
                auto &state = *m_gameplayTooling;
                if (state.playAfterBuild)
                    return Result<EditorBuildCommandEndpoint::Id>::Failure(MakeError(BuildAwaitingPlay));
                auto started = state.builds->StartIsolated(MakeGameplayBuildRequest(), stop);
                if (started.HasValue()) {
                    state.commandBuildSession = started.Value();
                    state.workspaceBuildSession = started.Value();
                }
                return started;
            },
            .status = [this](const EditorBuildCommandEndpoint::Id id) {
                const auto &state = *m_gameplayTooling;
                return state.commandBuildSession == id ? state.builds->Query(id) : std::nullopt;
            },
            .cancel = [this](const EditorBuildCommandEndpoint::Id id) {
                const auto &state = *m_gameplayTooling;
                return state.commandBuildSession == id && state.builds->RequestCancel(id);
            },
        });
        return tooling.buildCommandEndpoint;
    }

    /** @copydoc EditorWorkspaceController::BindGameplayTestCommands */
    std::weak_ptr<const EditorTestCommandEndpoint> EditorWorkspaceController::BindGameplayTestCommands(
        std::string project, const std::uint64_t authorizationRevision) {
        RevokeGameplayTestCommands();
        if (!m_gameplayTooling->tests || m_gameplayTooling->testEnvironment.ctest.empty())
            return {};
        m_gameplayTooling->testCommandEndpoint = std::make_shared<const EditorTestCommandEndpoint>(
            EditorTestCommandEndpoint{std::move(project), authorizationRevision, std::this_thread::get_id(),
                                      [this](const std::function<bool()> &stop) {
            auto started = m_gameplayTooling->tests->Start(ProjectRoot(), m_gameplayTooling->testEnvironment, stop);
            if (started.HasValue())
                m_gameplayTooling->commandTestOperation = started.Value();
            return started;
        }, [this](const OperationId id) {
            return m_gameplayTooling->commandTestOperation == id ? m_gameplayTooling->tests->Query(id) : std::nullopt;
        }, [this](const OperationId id) {
            return m_gameplayTooling->commandTestOperation == id && m_gameplayTooling->tests->RequestCancel(id);
        }});
        return m_gameplayTooling->testCommandEndpoint;
    }

    /** @copydoc EditorWorkspaceController::RevokeGameplayTestCommands */
    void EditorWorkspaceController::RevokeGameplayTestCommands() noexcept {
        m_gameplayTooling->testCommandEndpoint.reset();
        if (m_gameplayTooling->commandTestOperation) {
            static_cast<void>(m_gameplayTooling->tests->RequestCancel(*m_gameplayTooling->commandTestOperation));
            m_gameplayTooling->commandTestOperation.reset();
        }
    }

    /** @copydoc EditorWorkspaceController::RevokeWorkspaceCommands */
    void EditorWorkspaceController::RevokeWorkspaceCommands() noexcept {
        // Fence previews and approvals that are inside an authority callback with no visible review.
        if (m_agentSceneReviewSerial != std::numeric_limits<std::uint64_t>::max())
            ++m_agentSceneReviewSerial;
        if (SceneState().agentReview)
            SceneState().agentReview->lifetime.RequestCancellation();
        m_sourceCommandEndpoint.reset();
        RetireSceneInspectionBinding();
        RetireDebugCaptureBinding();
        RevokeGameplayTestCommands();
        m_gameplayTooling->buildCommandEndpoint.reset();
        if (m_gameplayTooling->commandBuildSession) {
            static_cast<void>(m_gameplayTooling->builds->RequestCancel(*m_gameplayTooling->commandBuildSession));
            m_gameplayTooling->commandBuildSession.reset();
        }
        RevokeSourceReviewValidation();
    }

    /** @copydoc EditorWorkspaceController::RevokeSourceReviewValidation */
    void EditorWorkspaceController::RevokeSourceReviewValidation() noexcept {
        if (auto &validation = m_sourceState->validation; validation) {
            if (validation->test)
                static_cast<void>(m_gameplayTooling->tests->RequestCancel(*validation->test));
            if (validation->build)
                static_cast<void>(m_gameplayTooling->builds->RequestCancel(*validation->build));
            validation.reset();
        }
    }

    /** @copydoc EditorWorkspaceController::PresentSourceCommand */
    Result<void> EditorWorkspaceController::PresentSourceCommand(const SourceDocumentId &path,
                                                                 std::optional<Language::LanguageLocation> target,
                                                                 const std::function<bool()> &stop) {
        auto shown =
            PresentEditorSource(*m_sourceOpenService, *m_workspacePanelHost, path, std::move(target), m_sourceOpenNavigator, stop);
        if (shown.HasError())
            return Result<void>::Failure(shown.ErrorValue());
        m_viewModel->Source().focus = std::move(shown).Value();
        RefreshSourceDocumentProjection();
        return Result<void>::Success();
    }
}  // namespace Horo::Editor
