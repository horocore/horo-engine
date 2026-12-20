#include "SourceDocumentView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Editor/WorkspaceDocumentTab.h"
#include "Horo/Runtime/Input.h"
#include "SourceLanguageProjection.h"
#include "SourceLanguageStatus.h"
#include "SourceWorkspacePresentation.h"
#include "editor/language/ScriptModuleSourceBinding.h"
#include "editor/source_editor/SourceEditorSession.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Keeps the first language action when the workspace command slot is empty. */
        struct LanguageActionSlot final {
            SourceDocumentViewAction &action;
            bool workspaceCommandPending;

            void Queue(SourceLanguageAction::Request next) const {
                if (!workspaceCommandPending && std::holds_alternative<std::monostate>(action))
                    action = SourceLanguageAction{std::move(next)};
            }
        };

        /** @brief Shows language evidence for a proposal baseline or its exact applied buffer. */
        void DrawSourceReviewDiagnostics(const EditorGuiContext &context, const SourceDocumentSnapshot &source,
                                         const SourceEditorView &presentation, const bool applied) {
            const bool reviewing = presentation.widget.ReviewStatus() == SourceReviewStatus::Ready;
            if (!reviewing && !applied)
                return;
            const auto &locale = context.localization;
            const auto counts = presentation.CurrentDiagnostics(source);
            const auto *label = reviewing ? "workspace.source_review.source_diagnostics" : "workspace.source_review.applied_diagnostics";
            const auto text = counts ? std::format("{} · {} {} · {} {}", locale.Get("editor", label),
                                                   locale.Get("editor", "workspace.source_review.errors"), counts->errors,
                                                   locale.Get("editor", "workspace.source_review.warnings"), counts->warnings)
                                     : locale.Get("editor", "workspace.source_review.diagnostics_unavailable");
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Muted(), context.theme.fonts);
        }

        /** @brief Exposes diagnostic navigation only for the exact active script revision. */
        const Language::LanguageDiagnostics *ActiveScriptDiagnostics(const SourceDocumentViewFrame &frame) {
            const auto &publication = frame.diagnostics;
            if (frame.language.family != SourceLanguage::HoroScript || !publication || !frame.source.IsCurrent() ||
                !frame.source.SharesStateWith(publication->context.source))
                return nullptr;
            const auto *diagnostics = std::get_if<Language::LanguageDiagnostics>(&publication->payload);
            return diagnostics && !diagnostics->items.empty() ? diagnostics : nullptr;
        }

        /** @brief Fits diagnostic navigation after Save when space permits and jumps to the selected byte range. */
        bool DrawScriptDiagnosticJump(const EditorGuiContext &context, const Language::LanguageDiagnostics &diagnostics,
                                      SourceEditorWidget &widget, const float rowRight, const float inset) {
            const auto &title = context.localization.Get("editor", "workspace.source_language.script_diagnostics");
            const auto id = title + "###ScriptDiagnostics";
            const auto &fonts = context.theme.fonts;
            const auto &metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Small);
            const float preferredWidth = [&] {
                const Theme::ScopedTextStyle style(fonts.sansCompact, metrics.fontSize, Theme::FontPx::SansCompact);
                return ImGui::CalcTextSize(title.c_str()).x + metrics.paddingX + Ui::ScaledLayoutValue(36.0F);
            }();
            if (ImGui::GetItemRectMax().x + inset + preferredWidth <= rowRight)
                ImGui::SameLine(0, inset);
            else
                ImGui::SetCursorPosX(ImGui::GetCursorStartPos().x + inset);
            const float width = std::clamp(rowRight - ImGui::GetCursorScreenPos().x, 1.0F, preferredWidth);
            std::string label;
            const Ui::ComboItemSource labels{.label = [&](const int index) {
                if (index == 0)
                    return title.c_str();
                const auto &item = diagnostics.items[static_cast<std::size_t>(index - 1)];
                label = std::format("{}. {}", index, item.message);
                return label.c_str();
            }};
            int choice = 0;
            ImGui::SetNextItemWidth(width);
            const bool changed = Ui::ComboControl(id.c_str(), &choice, static_cast<int>(diagnostics.items.size()) + 1, labels, fonts);
            if (width < preferredWidth && (ImGui::IsItemHovered() || ImGui::IsItemFocused()))
                Ui::ShowTooltip(title.c_str(), &fonts);
            if (!changed || choice == 0)
                return false;
            const auto span = diagnostics.items[static_cast<std::size_t>(choice - 1)].span;
            return widget.Select({span.start, span.end});
        }

        /** @brief Resolves the localized notice for the active source revision. */
        const char *LanguageNotice(const SourceLanguageStatusKind kind) {
            switch (kind) {
                case SourceLanguageStatusKind::Waiting:
                    return "workspace.source_language.waiting";
                case SourceLanguageStatusKind::Refused:
                    return "workspace.source_language.retry";
                case SourceLanguageStatusKind::NoDefinition:
                    return "workspace.source_language.no_definition";
                case SourceLanguageStatusKind::NoReferences:
                    return "workspace.source_language.no_references";
                case SourceLanguageStatusKind::NoDocumentSymbols:
                    return "workspace.source_language.no_document_symbols";
                case SourceLanguageStatusKind::NoCodeActions:
                    return "workspace.source_language.no_code_actions";
                case SourceLanguageStatusKind::NoCompletion:
                    return "workspace.source_language.no_completion";
                case SourceLanguageStatusKind::NoSymbol:
                    return "workspace.source_language.no_symbol";
                case SourceLanguageStatusKind::ScriptModuleUnavailable:
                    return "workspace.source_language.script_module_unavailable";
            }
            return "workspace.source_language.retry";
        }

        /** @brief Presents all returned project locations while the originating selection remains current. */
        void DrawSourceReferences(const EditorGuiContext &context, const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                  const std::shared_ptr<const SourceLanguageReferences> &result, const LanguageActionSlot &actions) {
            if (!result || !result->source.SharesStateWith(source) || result->view.viewId != view.viewId ||
                result->view.anchor != view.anchor || result->view.caret != view.caret)
                return;
            const auto &targets = result->navigation.targets;
            const auto &placeholder = context.localization.Get("editor", "workspace.source_language.choose_reference");
            std::string label;
            const Ui::ComboItemSource labels{.label = [&](const int index) {
                if (index == 0)
                    return placeholder.c_str();
                const auto &target = targets[static_cast<std::size_t>(index - 1)];
                label = std::format("{}:{}:{}", target.source.Value(), std::uint64_t{target.start.line} + 1,
                                    std::uint64_t{target.start.utf16Column} + 1);
                return label.c_str();
            }};
            int choice = 0;
            if (Ui::ComboControl("##SourceReferences", &choice, static_cast<int>(targets.size()) + 1, labels, context.theme.fonts) &&
                choice > 0)
                actions.Queue(SourceReferenceIntent{result, static_cast<std::size_t>(choice - 1)});
        }

        /** @brief Presents document-wide symbols while their source publication remains current. */
        void DrawSourceSymbols(const EditorGuiContext &context, const SourceDocumentSnapshot &source,
                               const std::shared_ptr<const SourceLanguageSymbols> &result, const LanguageActionSlot &actions) {
            if (!result || !result->source.SharesStateWith(source))
                return;
            const auto &symbols = result->symbols.items;
            const auto &placeholder = context.localization.Get("editor", "workspace.source_language.choose_document_symbol");
            const Ui::ComboItemSource labels{.label = [&](const int index) {
                return index == 0 ? placeholder.c_str() : symbols[static_cast<std::size_t>(index - 1)].name.c_str();
            }};
            int choice = 0;
            if (Ui::ComboControl("##SourceDocumentSymbols", &choice, static_cast<int>(symbols.size()) + 1, labels, context.theme.fonts) &&
                choice > 0)
                actions.Queue(SourceSymbolIntent{result, static_cast<std::size_t>(choice - 1)});
        }

        /** @brief Displays a typed result set in the shared dropdown at the originating view selection. */
        void DrawSourceCompletions(const EditorGuiContext &context, const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                   const std::shared_ptr<const SourceLanguageCompletions> &result, const LanguageActionSlot &actions) {
            if (!result || !result->source.SharesStateWith(source) || result->view.viewId != view.viewId ||
                result->view.anchor != view.anchor || result->view.caret != view.caret)
                return;
            const auto &items = result->completions.items;
            const auto &placeholder = context.localization.Get("editor", "workspace.source_language.choose_completion");
            int choice = 0;
            const Ui::ComboItemSource labels{.label = [&](const int index) {
                return index == 0 ? placeholder.c_str() : items[static_cast<std::size_t>(index - 1)].label.c_str();
            }};
            if (Ui::ComboControl("##SourceCompletions", &choice, static_cast<int>(items.size()) + 1, labels, context.theme.fonts) &&
                choice > 0)
                actions.Queue(SourceCompletionIntent{result, static_cast<std::size_t>(choice - 1)});
        }

        /** @brief Displays the exact replacements before the user confirms an action. */
        void DrawCodeActionPreview(const EditorGuiContext &context, const SourceCodeActionIntent &preview,
                                   const LanguageActionSlot &actions) {
            const auto &result = *preview.result;
            const auto &action = result.actions.items[preview.index];
            const auto text = [&context](const char *key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            const auto show = [&context](const std::string_view value) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, value, Theme::Text(), context.theme.fonts);
            };
            ImGui::BeginChild("##CodeActionPreview", {0, ImGui::GetTextLineHeightWithSpacing() * 8.0F});
            for (const auto &edit : action.edits) {
                show(text("workspace.source_language.code_action_before"));
                show(result.source.Text().substr(edit.span.start, edit.span.end - edit.span.start));
                show(text("workspace.source_language.code_action_after"));
                show(edit.replacement);
            }
            ImGui::EndChild();
            if (Ui::Button({.label = text("workspace.source_language.apply_code_action").c_str(), .font = context.theme.fonts.sans}))
                actions.Queue(SourceCodeActionIntent{preview.result, preview.index, SourceCodeActionDecision::Apply});
            if (Ui::Button({.label = text("workspace.source_language.dismiss_code_action").c_str(), .font = context.theme.fonts.sans}))
                actions.Queue(SourceCodeActionIntent{preview.result, preview.index, SourceCodeActionDecision::Dismiss});
        }

        /** @brief Displays actions only for the same source and selection used to request them. */
        void DrawSourceCodeActions(const EditorGuiContext &context, const SourceDocumentSnapshot &source, const SourceEditingView &view,
                                   const SourceDocumentLanguageFrame &language, const LanguageActionSlot &actions) {
            const auto &result = language.codeActions;
            if (!result || !result->source.SharesStateWith(source) || result->view.viewId != view.viewId ||
                result->view.anchor != view.anchor || result->view.caret != view.caret)
                return;
            const auto &items = result->actions.items;
            const auto &placeholder = context.localization.Get("editor", "workspace.source_language.choose_code_action");
            const Ui::ComboItemSource labels{.label = [&](const int index) {
                return index == 0 ? placeholder.c_str() : items[static_cast<std::size_t>(index - 1)].title.c_str();
            }};
            int choice = 0;
            if (Ui::ComboControl("##SourceCodeActions", &choice, static_cast<int>(items.size()) + 1, labels, context.theme.fonts) &&
                choice > 0)
                actions.Queue(SourceCodeActionIntent{result, static_cast<std::size_t>(choice - 1), SourceCodeActionDecision::Preview});
            if (const auto *preview = language.codeActionPreview; preview && preview->result == result && preview->index < items.size())
                DrawCodeActionPreview(context, *preview, actions);
        }

        /** @brief Offers the actions supported by the exact registered source adapter. */
        void DrawSourceLanguageActions(const EditorGuiContext &context, const SourceDocumentSnapshot &source,
                                       const SourceEditorWidget &widget, const SourceDocumentLanguageFrame &language,
                                       const LanguageActionSlot &output) {
            const bool script = language.family == SourceLanguage::HoroScript && language.scriptModuleBound;
            if (!script && language.family != SourceLanguage::Cpp)
                return;
            const auto notice = [&](const char *key) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, context.localization.Get("editor", key), Theme::Muted(),
                                context.theme.fonts);
            };
            if (!script && language.unavailable) {
                notice("workspace.source_language.unavailable");
                return;
            }
            if (!script && !language.configured)
                return;
            if (language.status && language.status->source.SharesStateWith(source))
                notice(LanguageNotice(language.status->kind));
            const auto view = widget.View();

            struct LanguageAction final {
                SourceLanguageRequestKind kind;
                const char *label;
            };
            using enum SourceLanguageRequestKind;
            constexpr std::array scriptActions{LanguageAction{Hover, "workspace.source_language.describe_symbol"},
                                               LanguageAction{Completion, "workspace.source_language.complete"}};
            constexpr std::array cppActions{LanguageAction{Definition, "workspace.source_language.definition"},
                                            LanguageAction{Completion, "workspace.source_language.complete"},
                                            LanguageAction{References, "workspace.source_language.references"},
                                            LanguageAction{Hover, "workspace.source_language.describe_symbol"},
                                            LanguageAction{Symbols, "workspace.source_language.document_symbols"},
                                            LanguageAction{CodeActions, "workspace.source_language.code_actions"}};
            const std::span<const LanguageAction> actions =
                script ? std::span<const LanguageAction>{scriptActions} : std::span<const LanguageAction>{cppActions};
            const Ui::ComboItemSource labels{.label = [&](const int index) {
                const auto *label = index == 0 ? (script ? "workspace.source_language.script_actions" : "workspace.source_language.actions")
                                               : actions[static_cast<std::size_t>(index - 1)].label;
                return context.localization.Get("editor", label).c_str();
            }};
            int action = 0;
            if (Ui::ComboControl("##SourceLanguageActions", &action, static_cast<int>(actions.size()) + 1, labels, context.theme.fonts) &&
                action > 0)
                output.Queue(SourceLanguageIntent{source.PublicationFence(), actions[static_cast<std::size_t>(action - 1)].kind, view});
            DrawSourceCompletions(context, source, view, language.completions, output);
            DrawSourceReferences(context, source, view, language.references, output);
            DrawSourceSymbols(context, source, language.symbols, output);
            DrawSourceCodeActions(context, source, view, language, output);
            if (const auto *hover = language.hover;
                hover && hover->source.SharesStateWith(source) && hover->view.viewId == view.viewId && hover->view.caret == view.caret) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, hover->text, Theme::Muted(), context.theme.fonts);
            }
        }
    }  // namespace

    /** @copydoc DrawSourceDocumentView */
    SourceDocumentViewOutput DrawSourceDocumentView(SourceEditorSession &session, const SourceDocumentViewFrame &frame,
                                                    const EditorGuiContext &context, const bool workspaceCommandPending) {
        SourceDocumentViewOutput output;
        const auto &source = frame.source;
        const auto &tokens = Theme::GetActiveTokens();
        const float inset = DesignSystem::SpacingFor(tokens, Ui::SpacingSize::Small);
        const auto cursor = ImGui::GetCursorPos();
        ImGui::SetCursorPos({cursor.x + inset, cursor.y + DesignSystem::SpacingFor(tokens, Ui::SpacingSize::XS)});
        if (Ui::Button({.label = context.localization.Get("editor", "workspace.documents.save").c_str(),
                        .enabled = frame.dirty,
                        .font = context.theme.fonts.sans,
                        .componentSize = Ui::ComponentSize::Small}))
            output.action = SourceSaveRequest{frame.instance, source.Revision(), {}};

        auto *presentation = session.Acquire(frame.instance);
        if (!presentation) {
            Ui::ErrorText(context.localization.Get("editor", "workspace.source_open.unavailable").c_str(), context.theme.fonts);
            return output;
        }
        auto &widget = presentation->widget;
        presentation->Publish(source);
        presentation->PublishDiagnostics(source, frame.diagnostics);
        if (frame.editingResult && frame.editingResult->HasValue())
            static_cast<void>(widget.Restore(frame.editingResult->Value()));
        const bool languageFocus = presentation->ApplyLanguageFocus(source, frame.focus);
        const float rowLeft = ImGui::GetCursorScreenPos().x + inset;
        const float rowRight = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x - inset;
        const auto *script = ActiveScriptDiagnostics(frame);
        const bool scriptFocus = script && DrawScriptDiagnosticJump(context, *script, widget, rowRight, inset);
        const float toolsLeft = std::max(rowLeft, rowRight - SourceEditorTools::ToolbarWidth());
        if (ImGui::GetItemRectMax().x + inset <= toolsLeft)
            ImGui::SameLine(0, inset);
        ImGui::SetCursorScreenPos({toolsLeft, ImGui::GetCursorScreenPos().y});
        auto toolIntent = presentation->tools.Draw(widget, source, frame.history, frame.editingResult, context);
        DrawSourceLanguageActions(context, source, widget, frame.language, {output.action, workspaceCommandPending});
        DrawSourceReviewDiagnostics(context, source, *presentation, frame.appliedReview);
        const bool focus =
            languageFocus || scriptFocus || session.NeedsFocus(frame.instance) || (!toolIntent && presentation->tools.TakeFocusRequest());
        const auto available = ImGui::GetContentRegionAvail();
        auto intent = widget.Draw({available.x, available.y, Theme::GetActiveTokens().sizes.uiScale, focus, !toolIntent,
                                   context.inputRouter ? &context.inputRouter->Profile() : &context.settings.settings.keymap.profile,
                                   static_cast<float>(context.settings.settings.codeFontSizePx), presentation->tools.HandledShortcut(),
                                   &context.settings.settings.codeEditor, context.settings.settings.codeFontFamily},
                                  &context.theme.fonts);
        output.textInputOwned = toolIntent.has_value() || widget.OwnsInput() || presentation->tools.OwnsInput();
        session.Presented(frame.instance);
        // A text or history edit takes priority over toolbar actions from the same frame.
        if (toolIntent)
            intent = std::move(toolIntent);
        if (intent)
            output.action = std::move(*intent);
        return output;
    }

    /** @copydoc DrawFocusedSourceDocument */
    std::optional<SourceDocumentViewOutput> DrawFocusedSourceDocument(SourceEditorSession &session,
                                                                      const std::span<const WorkspaceDocumentTab> tabs,
                                                                      const std::optional<DocumentInstanceId> active,
                                                                      const SourceWorkspacePresentation &sourceWorkspace,
                                                                      const EditorGuiContext &context, const bool workspaceCommandPending) {
        session.Retain(tabs);
        const auto tab = std::ranges::find_if(tabs, [active](const WorkspaceDocumentTab &candidate) {
            return candidate.identity.instance == active;
        });
        if (tab == tabs.end() || tab->identity.key.kind != DocumentKind::Source) {
            session.ClearFocus();
            return std::nullopt;
        }

        const auto index = static_cast<std::size_t>(std::count_if(tabs.begin(), tab, [](const WorkspaceDocumentTab &candidate) {
            return candidate.identity.key.kind == DocumentKind::Source;
        }));
        // Tab order can change before the matching source publication arrives.
        if (index >= sourceWorkspace.documents.size() || !sourceWorkspace.documents[index].IsCurrent() ||
            sourceWorkspace.documents[index].Identity() != tab->identity) {
            session.ClearFocus();
            Ui::ErrorText(context.localization.Get("editor", "workspace.source_open.unavailable").c_str(), context.theme.fonts);
            return SourceDocumentViewOutput{};
        }

        const auto &source = sourceWorkspace.documents[index];
        const auto &path = tab->identity.key.source;
        const auto family = ClassifySourceLanguage(path.Value());
        const auto diagnostics = sourceWorkspace.diagnostics.find(tab->identity.instance);
        const SourceDocumentViewFrame frame{
            .source = source,
            .editingResult = sourceWorkspace.editingResult,
            .focus = sourceWorkspace.focus,
            .diagnostics = diagnostics == sourceWorkspace.diagnostics.end() ? nullptr : diagnostics->second,
            .language = {.completions = sourceWorkspace.completions,
                         .references = sourceWorkspace.references,
                         .symbols = sourceWorkspace.symbols,
                         .codeActions = sourceWorkspace.codeActions,
                         .codeActionPreview = sourceWorkspace.codeActionPreview ? &*sourceWorkspace.codeActionPreview : nullptr,
                         .hover = sourceWorkspace.hover ? &*sourceWorkspace.hover : nullptr,
                         .status = sourceWorkspace.status ? &*sourceWorkspace.status : nullptr,
                         .family = family,
                         .scriptModuleBound = family == SourceLanguage::HoroScript &&
                                              Language::FindScriptModuleSourceBinding(sourceWorkspace.scriptBindings, path),
                         .configured = sourceWorkspace.languageConfigured,
                         .unavailable = sourceWorkspace.languageUnavailable},
            .instance = tab->identity.instance,
            .history = index < sourceWorkspace.history.size() ? sourceWorkspace.history[index] : SourceHistoryState{},
            .dirty = tab->dirty,
            .appliedReview = source.IsCurrent() && source.SharesStateWith(sourceWorkspace.appliedReview),
        };
        return DrawSourceDocumentView(session, frame, context, workspaceCommandPending);
    }
}  // namespace Horo::Editor
