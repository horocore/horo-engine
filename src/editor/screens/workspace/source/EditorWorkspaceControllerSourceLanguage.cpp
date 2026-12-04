#include "../EditorWorkspaceController.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "../docking/WorkspacePathText.h"
#include "Horo/Editor/SourceEditingCommands.h"
#include "Horo/Editor/SourceFileOpenService.h"
#include "Horo/Foundation/Logging/Logger.h"
#include "ScriptModuleHostServices.h"
#include "EditorWorkspaceSourceState.h"
#include "SourceLanguageAction.h"
#include "SourceLanguageProjection.h"
#include "SourceLanguageStatus.h"
#include "SourceWorkspacePresentation.h"
#include "editor/source_editor/HoroScriptAuthoringConfig.h"
#include "editor/source_editor/HoroScriptModuleLanguage.h"

#include <algorithm>

namespace Horo::Editor {
    namespace {
        constexpr auto SourceLanguageDeadline = std::chrono::seconds{10};
    }

    /** @copydoc EditorWorkspaceController::ProcessSourceLanguageAction */
    void EditorWorkspaceController::ProcessSourceLanguageAction(const SourceLanguageAction &action) {
        struct RouteAction final {
            EditorWorkspaceController &owner;

            void operator()(const SourceLanguageIntent &request) const {
                owner.RequestSourceLanguage(request);
            }

            void operator()(const SourceCompletionIntent &request) const {
                owner.ApplySourceCompletion(request);
            }

            void operator()(const SourceReferenceIntent &request) const {
                owner.OpenSourceReference(request);
            }

            void operator()(const SourceSymbolIntent &request) const {
                owner.SelectSourceSymbol(request);
            }

            void operator()(const SourceCodeActionIntent &request) const {
                owner.ReviewSourceCodeAction(request);
            }
        };
        std::visit(RouteAction{*this}, action.request);
    }

    /** @copydoc EditorWorkspaceController::BindSourceLanguage */
    void EditorWorkspaceController::BindSourceLanguage(IExternalProcessRunner &runner, Language::ClangdSettings settings) {
        m_sourceState->languageRunner = &runner;
        m_sourceState->clangdSettings = std::move(settings);
        PrepareSourceLanguage();
    }

    /** @copydoc EditorWorkspaceController::PrepareSourceLanguage */
    void EditorWorkspaceController::PrepareSourceLanguage() {
        if (!m_sourceState->languageRunner || m_sourceState->language)
            return;
        auto provider = Language::PrepareClangdProvider(*m_sourceOpenService, m_sourceState->clangdSettings);
        if (!provider.HasError()) {
            auto workspace =
                Language::ProjectLanguageWorkspace::Create(*m_sourceState->languageRunner, *m_sourceOpenService, std::span{&provider.Value(), 1});
            if (workspace.HasValue()) {
                m_sourceState->language = std::move(workspace).Value();
                m_viewModel->Source().languageConfigured = true;
                m_viewModel->Source().languageUnavailable = false;
                return;
            }
            LOG_WARN("editor.source.language", "%s", workspace.ErrorValue().message.c_str());
        } else {
            LOG_INFO("editor.source.language", "%s", provider.ErrorValue().message.c_str());
        }
        m_viewModel->Source().languageUnavailable = true;
    }

    /** @copydoc EditorWorkspaceController::ConfigureScriptLanguage */
    void EditorWorkspaceController::ConfigureScriptLanguage(std::shared_ptr<Extensions::ScriptModuleHostServices> host) {
        m_sourceState->scriptHost = std::move(host);
        if (m_sourceOpenService->ProjectRoot().empty())
            return;
        auto bindings = Language::LoadScriptModuleSourceBindings(m_sourceOpenService->ProjectRoot());
        if (bindings.HasError()) {
            LOG_WARN("editor.source.language", "%s", bindings.ErrorValue().message.c_str());
            return;
        }
        m_viewModel->Source().scriptBindings = std::move(bindings).Value();
    }

    /** @copydoc EditorWorkspaceController::CaptureScriptLanguageImports */
    Result<std::vector<Extensions::ScriptModuleApiMetadata>> EditorWorkspaceController::CaptureScriptLanguageImports(
        const SourceDocumentSnapshot &source) {
        using Output = Result<std::vector<Extensions::ScriptModuleApiMetadata>>;
        const auto identity = source.Identity();
        const auto *module = Language::FindScriptModuleSourceBinding(m_viewModel->Source().scriptBindings, identity.key.source);
        if (!module || !m_sourceState->scriptHost)
            return Output::Failure(MakeError(SourceDocumentErrors::Invalid));
        return m_sourceState->scriptHost->DescribeActiveModuleApis(module->package, module->module, m_sourceState->scriptProject.Lease());
    }

    /** @copydoc EditorWorkspaceController::QueryScriptLanguage */
    Result<Language::LanguageResult> EditorWorkspaceController::QueryScriptLanguage(const SourceDocumentSnapshot &source,
                                                                                   const SourceLanguageRequestKind kind,
                                                                                   const std::size_t caret) {
        using Output = Result<Language::LanguageResult>;
        const auto imports = CaptureScriptLanguageImports(source);
        const auto available = imports.HasValue() ? std::span<const Extensions::ScriptModuleApiMetadata>{imports.Value()}
                                                  : std::span<const Extensions::ScriptModuleApiMetadata>{};
        auto result = Language::QueryHoroScriptApi(source, kind, caret, available);
        if (imports.HasError() && result.HasValue() && std::holds_alternative<std::monostate>(result.Value().payload))
            return Output::Failure(imports.ErrorValue());
        return result;
    }

    /** @copydoc EditorWorkspaceController::RequestScriptLanguage */
    void EditorWorkspaceController::RequestScriptLanguage(const SourceDocumentSnapshot &source, const SourceLanguageRequestKind kind,
                                                          const SourceEditingView &view) {
        m_viewModel->Source().status.reset();
        auto queried = QueryScriptLanguage(source, kind, view.caret);
        if (queried.HasError()) {
            m_viewModel->Source().status = {source, SourceLanguageStatusKind::ScriptModuleUnavailable};
            return;
        }
        auto result = std::move(queried).Value();
        if (kind == SourceLanguageRequestKind::Completion) {
            AcceptSourceCompletions(result, view, true);
        } else {
            AcceptSourceHover(result, view, true);
        }
    }

    /** @copydoc EditorWorkspaceController::ScriptCompletionCurrent */
    bool EditorWorkspaceController::ScriptCompletionCurrent(const SourceLanguageCompletions &result, const std::size_t index) {
        const auto published = SourceDocuments().Snapshot(result.source.Identity().instance);
        if (published.HasError() || !published.Value().SharesStateWith(result.source))
            return false;
        const auto queried = QueryScriptLanguage(published.Value(), SourceLanguageRequestKind::Completion, result.view.caret);
        if (queried.HasError())
            return false;
        const auto *current = std::get_if<Language::LanguageCompletions>(&queried.Value().payload);
        return current && std::ranges::find(current->items, result.completions.items[index]) != current->items.end();
    }

    /** @copydoc EditorWorkspaceController::RequestSourceLanguage */
    void EditorWorkspaceController::RequestSourceLanguage(const SourceLanguageIntent &intent) {
        using enum SourceLanguageRequestKind;
        const auto active = m_viewModel->ActiveDocument();
        if (!active)
            return;
        const auto published = SourceDocuments().Snapshot(*active);
        if (published.HasError() || !published.Value().MatchesPublicationFence(intent.publication) || !published.Value().IsCurrent())
            return;

        const auto &source = published.Value();
        auto &state = *m_sourceState;
        auto &presentation = m_viewModel->Source();
        if (state.language && state.pendingLanguage)
            static_cast<void>(state.language->Cancel(state.pendingLanguage->request));
        state.pendingLanguage.reset();
        presentation.completions.reset();
        presentation.references.reset();
        presentation.symbols.reset();
        presentation.codeActions.reset();
        presentation.codeActionPreview.reset();
        presentation.hover.reset();
        if (Language::FindScriptModuleSourceBinding(presentation.scriptBindings, source.Identity().key.source)) {
            RequestScriptLanguage(source, intent.kind, intent.view);
            return;
        }
        if (!state.language || (intent.kind != Definition && intent.kind != Completion && intent.kind != References &&
                                  intent.kind != Hover && intent.kind != Symbols && intent.kind != CodeActions))
            return;
        Language::LspSourceQuery selection{.offset = intent.view.caret};
        if (intent.kind == CodeActions) {
            const auto [start, end] = std::minmax(intent.view.anchor, intent.view.caret);
            selection = {.offset = start, .length = end - start};
        }
        const auto request = state.language->Request(source, intent.kind, selection);
        if (request.HasError()) {
            presentation.status = {source, SourceLanguageStatusKind::Refused};
            return;
        }
        state.pendingLanguage =
            SourceState::PendingLanguage{source, intent.kind, intent.view, request.Value(),
                                         Language::ProjectLanguageWorkspace::Clock::now() + SourceLanguageDeadline};
        presentation.status = {source, SourceLanguageStatusKind::Waiting};
    }

    /** @copydoc EditorWorkspaceController::ExpireSourceLanguageRequest */
    void EditorWorkspaceController::ExpireSourceLanguageRequest(const Language::ProjectLanguageWorkspace::Clock::time_point now) {
        if (!m_sourceState->pendingLanguage)
            return;
        const auto &pending = *m_sourceState->pendingLanguage;
        const auto &source = pending.source;
        const bool stillActive = source.IsCurrent() && source.Identity().instance == m_viewModel->ActiveDocument();
        if (stillActive && now < pending.deadline && !m_viewModel->Source().languageUnavailable)
            return;
        static_cast<void>(m_sourceState->language->Cancel(pending.request));
        if (stillActive)
            m_viewModel->Source().status = {source, SourceLanguageStatusKind::Refused};
        else
            m_viewModel->Source().status.reset();
        m_sourceState->pendingLanguage.reset();
    }

    /** @copydoc EditorWorkspaceController::FocusSourceLocation */
    bool EditorWorkspaceController::FocusSourceLocation(const Language::LanguageLocation &target) {
        const auto path = std::filesystem::u8path(target.source.Value());
        if (m_sourceOpenService->Classify(path).kind != SourceFileKind::NativeSource)
            return false;
        return PresentSourceCommand(target.source, target, [] {
            return false;
        }).HasValue();
    }

    /** @copydoc EditorWorkspaceController::AcceptSourceLanguage */
    void EditorWorkspaceController::AcceptSourceLanguage(Language::LanguageResult result) {
        const auto &pending = m_sourceState->pendingLanguage;
        if (!pending || result.context.kind != pending->kind || !result.context.source.SharesStateWith(pending->source))
            return;
        const auto view = pending->view;
        m_sourceState->pendingLanguage.reset();
        m_viewModel->Source().status.reset();
        if (std::holds_alternative<Language::LanguageServerFailure>(result.payload)) {
            m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::Refused};
            return;
        }
        if (result.context.kind == SourceLanguageRequestKind::Completion) {
            AcceptSourceCompletions(result, view);
            return;
        }
        if (result.context.kind == SourceLanguageRequestKind::Hover) {
            AcceptSourceHover(result, view);
            return;
        }
        if (result.context.kind == SourceLanguageRequestKind::Symbols) {
            AcceptSourceSymbols(result);
            return;
        }
        if (result.context.kind == SourceLanguageRequestKind::CodeActions) {
            AcceptSourceCodeActions(result, view);
            return;
        }
        auto *navigation = std::get_if<Language::LanguageNavigation>(&result.payload);
        if (result.context.kind == SourceLanguageRequestKind::References) {
            if (!navigation || navigation->targets.empty()) {
                m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::NoReferences};
                return;
            }
            m_viewModel->Source().references = std::make_shared<const SourceLanguageReferences>(
                SourceLanguageReferences{std::move(result.context.source), view, std::move(*navigation)});
            return;
        }
        if (!navigation || navigation->targets.empty() || !FocusSourceLocation(navigation->targets.front()))
            m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::NoDefinition};
    }

    /** @copydoc EditorWorkspaceController::AcceptSourceCodeActions */
    void EditorWorkspaceController::AcceptSourceCodeActions(Language::LanguageResult &result, const SourceEditingView &view) {
        auto *actions = std::get_if<Language::LanguageCodeActions>(&result.payload);
        if (actions) {
            std::erase_if(actions->items, [](const Language::LanguageCodeAction &action) {
                return action.edits.empty();
            });
        }
        if (!actions || actions->items.empty()) {
            m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::NoCodeActions};
            return;
        }
        m_viewModel->Source().codeActions = std::make_shared<const SourceLanguageCodeActions>(
            SourceLanguageCodeActions{std::move(result.context.source), view, std::move(*actions)});
    }

    /** @copydoc EditorWorkspaceController::ReviewSourceCodeAction */
    void EditorWorkspaceController::ReviewSourceCodeAction(const SourceCodeActionIntent &intent) {
        const auto &result = intent.result;
        if (!result || result != m_viewModel->Source().codeActions || !result->source.IsCurrent() ||
            result->source.Identity().instance != m_viewModel->ActiveDocument() ||
            intent.index >= result->actions.items.size())
            return;
        if (intent.decision == SourceCodeActionDecision::Preview) {
            m_viewModel->Source().codeActionPreview = intent;
            return;
        }
        const auto &preview = m_viewModel->Source().codeActionPreview;
        if (!preview || preview->result != result || preview->index != intent.index)
            return;
        m_viewModel->Source().codeActionPreview.reset();
        if (intent.decision != SourceCodeActionDecision::Apply)
            return;
        m_viewModel->Source().codeActions.reset();
        auto plan = Language::PlanLanguageCodeAction(result->source, result->view, result->actions.items[intent.index]);
        if (plan.HasError()) {
            m_viewModel->Source().editingResult = Result<SourceEditingPublication>::Failure(std::move(plan).ErrorValue());
            return;
        }
        m_viewModel->Source().editingResult =
            SubmitSourceEditingCommand(SourceDocuments(),
                                       SourceEditSubmission{result->source.Identity().instance, std::move(plan).Value()});
    }

    /** @copydoc EditorWorkspaceController::AcceptSourceSymbols */
    void EditorWorkspaceController::AcceptSourceSymbols(Language::LanguageResult &result) {
        auto *symbols = std::get_if<Language::LanguageSymbols>(&result.payload);
        if (!symbols || symbols->items.empty()) {
            m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::NoDocumentSymbols};
            return;
        }
        m_viewModel->Source().symbols =
            std::make_shared<const SourceLanguageSymbols>(SourceLanguageSymbols{std::move(result.context.source), std::move(*symbols)});
    }

    /** @copydoc EditorWorkspaceController::SelectSourceSymbol */
    void EditorWorkspaceController::SelectSourceSymbol(const SourceSymbolIntent &intent) {
        const auto &result = intent.result;
        if (!result || result != m_viewModel->Source().symbols || !result->source.IsCurrent() ||
            result->source.Identity().instance != m_viewModel->ActiveDocument() ||
            intent.index >= result->symbols.items.size())
            return;
        m_viewModel->Source().focus = std::make_shared<const Language::LanguageSourceFocus>(
            Language::LanguageSourceFocus{result->source, result->symbols.items[intent.index].selection});
    }

    /** @copydoc EditorWorkspaceController::AcceptSourceHover */
    void EditorWorkspaceController::AcceptSourceHover(Language::LanguageResult &result, const SourceEditingView &view,
                                                      const bool fromScriptModule) {
        auto *hover = std::get_if<Language::LanguageHover>(&result.payload);
        if (!hover || hover->text.empty()) {
            m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::NoSymbol};
            return;
        }
        m_viewModel->Source().hover = {std::move(result.context.source), view, std::move(hover->text), fromScriptModule};
    }

    /** @copydoc EditorWorkspaceController::OpenSourceReference */
    void EditorWorkspaceController::OpenSourceReference(const SourceReferenceIntent &intent) {
        const auto &result = intent.result;
        if (!result || result != m_viewModel->Source().references || !result->source.IsCurrent() ||
            result->source.Identity().instance != m_viewModel->ActiveDocument() ||
            intent.index >= result->navigation.targets.size())
            return;
        if (!FocusSourceLocation(result->navigation.targets[intent.index]))
            m_viewModel->Source().status = {result->source, SourceLanguageStatusKind::Refused};
        else
            m_viewModel->Source().status.reset();
    }

    /** @copydoc EditorWorkspaceController::AcceptSourceCompletions */
    void EditorWorkspaceController::AcceptSourceCompletions(Language::LanguageResult &result, const SourceEditingView &view,
                                                            const bool fromScriptModule) {
        auto *completions = std::get_if<Language::LanguageCompletions>(&result.payload);
        if (!completions || completions->items.empty()) {
            m_viewModel->Source().status = {result.context.source, SourceLanguageStatusKind::NoCompletion};
            return;
        }
        m_viewModel->Source().completions = std::make_shared<const SourceLanguageCompletions>(
            SourceLanguageCompletions{std::move(result.context.source), view, std::move(*completions), fromScriptModule});
    }

    /** @copydoc EditorWorkspaceController::ApplySourceCompletion */
    void EditorWorkspaceController::ApplySourceCompletion(const SourceCompletionIntent &intent) {
        const auto &result = intent.result;
        if (!result || result != m_viewModel->Source().completions || !result->source.IsCurrent() ||
            result->source.Identity().instance != m_viewModel->ActiveDocument() ||
            intent.index >= result->completions.items.size())
            return;
        m_viewModel->Source().completions.reset();
        if (result->fromScriptModule && !ScriptCompletionCurrent(*result, intent.index)) {
            m_viewModel->Source().status = {result->source, SourceLanguageStatusKind::ScriptModuleUnavailable};
            return;
        }
        auto completion = Language::PlanLanguageCompletion(result->source, result->view, result->completions.items[intent.index]);
        if (completion.HasError()) {
            m_viewModel->Source().editingResult = Result<SourceEditingPublication>::Failure(std::move(completion).ErrorValue());
            return;
        }
        m_viewModel->Source().editingResult =
            SubmitSourceEditingCommand(SourceDocuments(),
                                       SourceEditSubmission{result->source.Identity().instance, std::move(completion).Value()});
    }

    /** @copydoc EditorWorkspaceController::RetireStaleSourceLanguageProjections */
    void EditorWorkspaceController::RetireStaleSourceLanguageProjections() {
        if (m_viewModel->Source().status && !m_viewModel->Source().status->source.IsCurrent())
            m_viewModel->Source().status.reset();
        if (m_viewModel->Source().focus && !m_viewModel->Source().focus->source.IsCurrent())
            m_viewModel->Source().focus.reset();
        if (m_viewModel->Source().completions && !m_viewModel->Source().completions->source.IsCurrent())
            m_viewModel->Source().completions.reset();
        if (m_viewModel->Source().references && !m_viewModel->Source().references->source.IsCurrent())
            m_viewModel->Source().references.reset();
        if (m_viewModel->Source().symbols && !m_viewModel->Source().symbols->source.IsCurrent())
            m_viewModel->Source().symbols.reset();
        if (m_viewModel->Source().codeActions && !m_viewModel->Source().codeActions->source.IsCurrent()) {
            m_viewModel->Source().codeActionPreview.reset();
            m_viewModel->Source().codeActions.reset();
        }
        if (m_viewModel->Source().hover && !m_viewModel->Source().hover->source.IsCurrent())
            m_viewModel->Source().hover.reset();
        std::erase_if(m_viewModel->Source().diagnostics, [](const auto &entry) {
            return !entry.second->context.source.IsCurrent();
        });
    }

    /** @copydoc EditorWorkspaceController::UpdateSourceLanguage */
    void EditorWorkspaceController::UpdateSourceLanguage() {
        RetireStaleSourceLanguageProjections();
        UpdateScriptLanguageRevision();
        UpdateScriptSyntax();
        if (!m_sourceState->language)
            return;
        const auto now = Language::ProjectLanguageWorkspace::Clock::now();
        ExpireSourceLanguageRequest(now);
        for (auto &result : m_sourceState->language->Poll(m_viewModel->Source().documents, now)) {
            if (std::holds_alternative<Language::LanguageDiagnostics>(result.payload))
                PublishSourceLanguageDiagnostics(std::move(result));
            else
                AcceptSourceLanguage(std::move(result));
        }
        if (const auto *error = m_sourceState->language->ProviderError(Language::ClangdProviderId);
            error && !m_viewModel->Source().languageUnavailable) {
            m_viewModel->Source().languageUnavailable = true;
            std::erase_if(m_viewModel->Source().diagnostics, [this](const auto &entry) {
                const auto path = WorkspaceNativePath(entry.second->context.source.Identity().key.source.Value());
                return m_sourceOpenService->Classify(path).kind == SourceFileKind::NativeSource;
            });
            LOG_WARN("editor.source.language", "%s", error->message.c_str());
        }
    }

    /** @copydoc EditorWorkspaceController::UpdateScriptLanguageRevision */
    void EditorWorkspaceController::UpdateScriptLanguageRevision() {
        const auto revision = ScriptAuthoringApiRevision();
        if (revision == m_sourceState->scriptApiRevision)
            return;
        m_sourceState->scriptApiRevision = revision;
        if (m_viewModel->Source().hover && m_viewModel->Source().hover->fromScriptModule)
            m_viewModel->Source().hover.reset();
        if (m_viewModel->Source().completions && m_viewModel->Source().completions->fromScriptModule)
            m_viewModel->Source().completions.reset();
        std::erase_if(m_viewModel->Source().diagnostics, [](const auto &entry) {
            const auto *diagnostics = std::get_if<Language::LanguageDiagnostics>(&entry.second->payload);
            return diagnostics && std::ranges::any_of(diagnostics->items, [](const Language::LanguageDiagnostic &item) {
                return item.code == Language::LanguageDiagnosticCode::UnknownScriptImportMember;
            });
        });
    }

    /** @copydoc EditorWorkspaceController::ScriptAuthoringApiRevision */
    std::uint64_t EditorWorkspaceController::ScriptAuthoringApiRevision() const noexcept {
        return m_sourceState->scriptHost ? m_sourceState->scriptHost->AuthoringApiRevision() : 0;
    }

    /** @copydoc EditorWorkspaceController::UpdateScriptSyntax */
    void EditorWorkspaceController::UpdateScriptSyntax() {
        if (!m_sourceRecoveryJobs)
            return;
        const auto active = m_viewModel->ActiveDocument();
        const auto tabs = m_viewModel->DocumentTabs();
        const auto found = std::ranges::find_if(tabs, [active](const WorkspaceDocumentTab &tab) {
            return tab.identity.instance == active;
        });
        SourceDocumentSnapshot source;
        if (found != tabs.end() && found->identity.key.kind == DocumentKind::Source) {
            auto captured = SourceDocuments().Snapshot(found->identity.instance);
            if (captured.HasValue())
                source = std::move(captured).Value();
        }
        auto publication = m_sourceState->scriptSyntax.Poll(*m_sourceRecoveryJobs, *m_sourceOpenService, source, m_sourceState->scriptApiRevision,
                                               [this](const SourceDocumentSnapshot &current) {
            auto imports = CaptureScriptLanguageImports(current);
            return imports.HasValue() ? std::move(imports).Value() : std::vector<Extensions::ScriptModuleApiMetadata>{};
        });
        if (publication)
            PublishScriptDiagnostics(std::move(*publication));
    }

    /** @copydoc EditorWorkspaceController::PublishScriptDiagnostics */
    void EditorWorkspaceController::PublishScriptDiagnostics(Language::LanguageResult publication) {
        if (ScriptAuthoringApiRevision() != m_sourceState->scriptApiRevision)
            return;
        for (auto &item : std::get<Language::LanguageDiagnostics>(publication.payload).items) {
            if (item.code == Language::LanguageDiagnosticCode::UnknownScriptImportMember) {
                item.message = Localized("workspace.source_language.unknown_script_member",
                                         "The registered import schema does not contain this member.");
            }
        }
        PublishSourceLanguageDiagnostics(std::move(publication));
    }

    /** @copydoc EditorWorkspaceController::PublishSourceLanguageDiagnostics */
    void EditorWorkspaceController::PublishSourceLanguageDiagnostics(Language::LanguageResult result) {
        const auto instance = result.context.source.Identity().instance;
        m_viewModel->Source().diagnostics.insert_or_assign(instance,
                                                               std::make_shared<const Language::LanguageResult>(std::move(result)));
    }
}  // namespace Horo::Editor
