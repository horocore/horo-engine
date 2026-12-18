#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserDialogs.h"

#include "Horo/AI/DecisionPlanCodec.h"
#include "Horo/Assets/AssetImportReason.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiModal.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardKeyWidgets.h"
#include "editor/screens/workspace/ai/decisions/panels/DecisionTaskPalette.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserLabels.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <span>
#include <string>
#include <utility>

namespace Horo::Editor {
    namespace {
        [[nodiscard]] std::string FormatByteSize(const std::uintmax_t bytes) {
            if (bytes < 1024U)
                return std::format("{} B", bytes);
            if (bytes < 1024U * 1024U)
                return std::format("{:.1f} KB", static_cast<double>(bytes) / 1024.0);
            return std::format("{:.1f} MB", static_cast<double>(bytes) / (1024.0 * 1024.0));
        }

        void PushModalStyle() {
            ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {20.0F, 18.0F});
            ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 6.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 1.0F);
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {8.0F, 8.0F});
            ImGui::PushStyleColor(ImGuiCol_PopupBg, Theme::Bg1());
            ImGui::PushStyleColor(ImGuiCol_Border, Theme::BorderStrong());
            ImGui::PushStyleColor(ImGuiCol_Text, Theme::Text());
            ImGui::PushStyleColor(ImGuiCol_Separator, Theme::Border());
            ImVec4 dim = Theme::Bg0();
            dim.w = 0.72F;
            ImGui::PushStyleColor(ImGuiCol_ModalWindowDimBg, dim);
        }

        void PopModalStyle() {
            ImGui::PopStyleColor(5);
            ImGui::PopStyleVar(4);
        }

        void DrawModalHeading(const std::string &title, const EditorGuiContext &context) {
            Theme::ScopedTextStyle textStyle(context.theme.fonts.sansEmphasis, Theme::TextPx::Heading(), Theme::FontPx::SansEmphasis);
            ImGui::TextColored(Theme::Text(), "%s", title.c_str());
            ImGui::Dummy({0.0F, 2.0F});
            ImGui::Separator();
            ImGui::Dummy({0.0F, 4.0F});
        }

        [[nodiscard]] bool DrawClosableModalHeading(const std::string &title, const EditorGuiContext &context) {
            constexpr float closeSize = 22.0F;
            const float headerY = ImGui::GetCursorPosY();
            {
                Theme::ScopedTextStyle textStyle(context.theme.fonts.sansEmphasis, Theme::TextPx::Heading(), Theme::FontPx::SansEmphasis);
                ImGui::TextColored(Theme::Text(), "%s", title.c_str());
            }
            ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - closeSize);
            ImGui::SetCursorPosY(headerY);
            const bool close = Ui::IconCloseButton("##CloseAssetInfo", {closeSize, closeSize});
            ImGui::SetCursorPosY(headerY + closeSize + 5.0F);
            ImGui::Separator();
            ImGui::Dummy({0.0F, 2.0F});
            return close;
        }

        void DrawInfoRow(const char *label, const char *value, const EditorGuiContext &context) {
            ImGui::PushID(label);
            if (!ImGui::BeginTable("##AssetInfoRow", 2, ImGuiTableFlags_SizingStretchProp)) {
                ImGui::PopID();
                return;
            }
            const float labelWidth = std::clamp(ImGui::GetContentRegionAvail().x * 0.30F, 72.0F, 132.0F);
            ImGui::TableSetupColumn("label", ImGuiTableColumnFlags_WidthFixed, labelWidth);
            ImGui::TableSetupColumn("value", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableNextRow();
            ImGui::TableSetColumnIndex(0);
            {
                Theme::ScopedTextStyle textStyle(context.theme.fonts.sans, Theme::TextPx::Label(), Theme::FontPx::Sans);
                ImGui::TextColored(Theme::Muted(), "%s", label);
            }
            ImGui::TableSetColumnIndex(1);
            {
                Theme::ScopedTextStyle textStyle(context.theme.fonts.sansCompact, Theme::TextPx::Body(), Theme::FontPx::SansCompact);
                ImGui::PushStyleColor(ImGuiCol_Text, Theme::Text());
                ImGui::PushTextWrapPos(0.0F);
                ImGui::TextWrapped("%s", value);
                ImGui::PopTextWrapPos();
                ImGui::PopStyleColor();
            }
            ImGui::EndTable();
            ImGui::Separator();
            ImGui::PopID();
        }

        [[nodiscard]] std::string FormatImporterInfo(const ContentBrowserEntry &entry, const std::string &none) {
            if (entry.importerContributionId.empty()) {
                return none;
            }
            std::string result = entry.importerContributionId;
            if (!entry.importerVersion.empty()) {
                result += " @ " + entry.importerVersion;
            }
            if (entry.importerChanged) {
                result += " \xE2\x86\x92 " + entry.activeImporterVersion;
            }
            return result;
        }

        [[nodiscard]] std::string FormatModuleInfo(const ContentBrowserEntry &entry, const std::string &none) {
            if (entry.importerModuleId.empty()) {
                return none;
            }
            std::string result = entry.importerModuleId;
            if (!entry.importerModuleVersion.empty()) {
                result += " @ " + entry.importerModuleVersion;
            }
            if (entry.moduleChanged) {
                result += " \xE2\x86\x92 " + entry.activeImporterModuleId + " @ " + entry.activeImporterModuleVersion;
            }
            return result;
        }

        [[nodiscard]] std::string FormatReimportState(const ContentBrowserEntry &entry, const ILocalizationService &localization) {
            std::string reimportState = AssetBrowserText.Text(localization, "info.reimport_manual");
            if (entry.sourceChanged) {
                reimportState = AssetBrowserText.Text(localization, "info.reimport_source_stale");
            }
            if (entry.importerChanged || entry.moduleChanged) {
                if (entry.sourceChanged) {
                    reimportState += ", ";
                } else {
                    reimportState.clear();
                }
                const char *key = entry.moduleChanged ? "info.reimport_module_changed" : "info.reimport_importer_changed";
                reimportState += AssetBrowserText.Text(localization, key);
            }
            return reimportState;
        }

        [[nodiscard]] std::string FormatLastImportReasons(const ContentBrowserEntry &entry, const ILocalizationService &localization) {
            using enum Assets::AssetImportReason;
            std::string lastImport;
            for (const Assets::AssetImportReason reason : entry.lastImportReasons) {
                const char *key = nullptr;
                switch (reason) {
                    case InitialImport:
                        key = "info.import_reason_initial";
                        break;
                    case ManualReimport:
                        key = "info.import_reason_manual";
                        break;
                    case SourceChanged:
                        key = "info.reimport_source_changed";
                        break;
                    case ImporterChanged:
                        key = "info.reimport_importer_changed";
                        break;
                    case ModuleChanged:
                        key = "info.reimport_module_changed";
                        break;
                }
                if (key != nullptr) {
                    if (!lastImport.empty()) {
                        lastImport += ", ";
                    }
                    lastImport += AssetBrowserText.Text(localization, key);
                }
            }
            return lastImport;
        }

        void DrawDeleteDialogEntryDetails(const ContentBrowserEntry &entry, const EditorGuiContext &context) {
            ImGui::Dummy({0.0F, 6.0F});
            ImGui::TextColored(Theme::Text(), "%s", entry.displayName.c_str());
            if (entry.kind != ContentBrowserEntryKind::Asset) {
                return;
            }
            const std::string dependencyCount = std::to_string(entry.dependencyCount);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "delete.dependencies").c_str(), dependencyCount.c_str(), context);
            if (entry.dependencyCount > 0) {
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0F);
                ImGui::TextColored(Theme::Warn(), "%s", AssetBrowserText.Text(context.localization, "delete.dependency_warning").c_str());
                ImGui::PopTextWrapPos();
            }
        }

        void DrawAssetDetailsRows(const ContentBrowserEntry &entry, const EditorGuiContext &context) {
            const std::string &none = AssetBrowserText.Text(context.localization, "info.none");
            const std::string size = FormatByteSize(entry.byteSize);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.type").c_str(),
                        entry.assetType.empty() ? none.c_str() : entry.assetType.c_str(), context);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.asset_id").c_str(),
                        entry.assetId.empty() ? none.c_str() : entry.assetId.c_str(), context);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.registration").c_str(),
                        AssetBrowserText.Text(context.localization, entry.registered ? "info.registered" : "info.unregistered").c_str(),
                        context);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.size").c_str(), size.c_str(), context);
            const std::string importer = FormatImporterInfo(entry, none);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.importer").c_str(), importer.c_str(), context);
            const std::string moduleInfo = FormatModuleInfo(entry, none);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.module").c_str(), moduleInfo.c_str(), context);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.source").c_str(),
                        entry.absoluteImportSourcePath.empty() ? none.c_str() : entry.absoluteImportSourcePath.c_str(), context);
            const std::string reimportState = FormatReimportState(entry, context.localization);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.reimport_status").c_str(),
                        entry.canReimport ? reimportState.c_str() : none.c_str(), context);
            const std::string lastImport = FormatLastImportReasons(entry, context.localization);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.last_import_reason").c_str(),
                        lastImport.empty() ? none.c_str() : lastImport.c_str(), context);
            DrawInfoRow(AssetBrowserText.Text(context.localization, "info.metadata").c_str(),
                        entry.absoluteMetadataPath.empty() ? none.c_str() : entry.absoluteMetadataPath.c_str(), context);
        }

        void DrawInfoPopup(AssetBrowserInteractionState &state, const EditorGuiContext &context) {
            constexpr const char *popupId = "##ContentBrowserInfo";
            if (state.openAssetInfo) {
                ImGui::OpenPopup(popupId);
                state.openAssetInfo = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float popupWidth = std::max(160.0F, std::min(560.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({popupWidth, 0.0F}, {popupWidth, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                if (DrawClosableModalHeading(AssetBrowserText.Text(context.localization, "info.title"), context))
                    ImGui::CloseCurrentPopup();
                if (state.popupEntry.has_value()) {
                    const auto &entry = *state.popupEntry;
                    DrawInfoRow(AssetBrowserText.Text(context.localization, "info.name").c_str(), entry.displayName.c_str(), context);
                    ImGui::Dummy({0.0F, 2.0F});
                    DrawInfoRow(AssetBrowserText.Text(context.localization, "info.path").c_str(), entry.absolutePath.c_str(), context);
                    if (entry.kind == ContentBrowserEntryKind::Asset) {
                        DrawAssetDetailsRows(entry, context);
                    }
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        void DrawRenamePopup(AssetBrowserInteractionState &state, const AssetBrowserCommandSink &emit, const EditorGuiContext &context) {
            constexpr const char *popupId = "##ContentBrowserRename";
            if (state.openRename) {
                ImGui::OpenPopup(popupId);
                state.openRename = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float popupWidth = std::max(160.0F, std::min(460.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({popupWidth, 0.0F}, {popupWidth, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                DrawModalHeading(AssetBrowserText.Text(context.localization, "rename.title"), context);
                Ui::FieldLabel(AssetBrowserText.Text(context.localization, "rename.name").c_str(), context.theme.fonts);
                static_cast<void>(Ui::InputTextControl("##ContentBrowserRenameInput", state.renameBuffer.data(), state.renameBuffer.size(),
                                                       context.theme.fonts));
                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({
                        .label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                        .size = {92.0F, 32.0F},
                        .variant = Ui::ButtonVariant::Secondary,
                        .font = context.theme.fonts.sans,
                    })) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (Ui::Button({
                        .label = AssetBrowserText.Text(context.localization, "action.rename").c_str(),
                        .size = {92.0F, 32.0F},
                        .variant = Ui::ButtonVariant::Primary,
                        .enabled = state.renameBuffer[0] != '\0',
                        .font = context.theme.fonts.sans,
                    }) &&
                    state.popupEntry.has_value()) {
                    emit(AssetBrowserInteractionSession::Rename(state.popupEntry->absolutePath, state.renameBuffer.data()));
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        void DrawDeletePopup(AssetBrowserInteractionState &state, const AssetBrowserCommandSink &emit, const EditorGuiContext &context) {
            constexpr const char *popupId = "##ContentBrowserDelete";
            if (state.openDeleteConfirmation) {
                ImGui::OpenPopup(popupId);
                state.openDeleteConfirmation = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float popupWidth = std::max(160.0F, std::min(480.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({popupWidth, 0.0F}, {popupWidth, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                DrawModalHeading(AssetBrowserText.Text(context.localization, "delete.title"), context);
                ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + 400.0F);
                ImGui::TextColored(Theme::Muted(), "%s", AssetBrowserText.Text(context.localization, "delete.message").c_str());
                ImGui::PopTextWrapPos();
                if (state.popupEntry.has_value()) {
                    DrawDeleteDialogEntryDetails(*state.popupEntry, context);
                }

                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({
                        .label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                        .size = {92.0F, 32.0F},
                        .variant = Ui::ButtonVariant::Secondary,
                        .font = context.theme.fonts.sans,
                    })) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (Ui::Button({
                        .label = AssetBrowserText.Text(context.localization, "action.delete").c_str(),
                        .size = {92.0F, 32.0F},
                        .variant = Ui::ButtonVariant::Primary,
                        .font = context.theme.fonts.sans,
                    }) &&
                    state.popupEntry.has_value()) {
                    emit(AssetBrowserInteractionSession::Delete(state.popupEntry->absolutePath));
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        void DrawCreateEntryPopup(AssetBrowserInteractionState &state, const std::string_view directory,
                                  const AssetBrowserCommandSink &emit, const EditorGuiContext &context) {
            constexpr const char *popupId = "##ContentBrowserCreateFolder";
            if (state.openCreateEntry) {
                ImGui::OpenPopup(popupId);
                state.openCreateEntry = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float popupWidth = std::max(160.0F, std::min(460.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({popupWidth, 0.0F}, {popupWidth, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                const bool sequence = state.sequenceDirectory.has_value();
                const auto action = sequence ? "action.create_sequence" : "action.create_folder";
                DrawModalHeading(AssetBrowserText.Text(context.localization, sequence ? action : "create_folder.title"), context);
                Ui::FieldLabel(AssetBrowserText.Text(context.localization, sequence ? "create_sequence.name" : "create_folder.name")
                                   .c_str(),
                               context.theme.fonts);
                static_cast<void>(Ui::InputTextControl("##ContentBrowserCreateFolderInput", state.entryNameBuffer.data(),
                                                       state.entryNameBuffer.size(), context.theme.fonts));
                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({
                        .label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                        .size = {92.0F, 32.0F},
                        .variant = Ui::ButtonVariant::Secondary,
                        .font = context.theme.fonts.sans,
                    })) {
                    ImGui::CloseCurrentPopup();
                }
                ImGui::SameLine();
                if (Ui::Button({
                        .label = AssetBrowserText.Text(context.localization, action).c_str(),
                        .variant = Ui::ButtonVariant::Primary,
                        .enabled = state.entryNameBuffer[0] != '\0',
                        .font = context.theme.fonts.sans,
                    })) {
                    const auto name = state.entryNameBuffer.data();
                    emit(sequence ? AssetBrowserInteractionSession::CreateSequence(*state.sequenceDirectory, name)
                                  : AssetBrowserInteractionSession::CreateFolder(directory, name));
                    ImGui::CloseCurrentPopup();
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        /** @brief Selects an exact catalogued saved asset without doing filesystem work while drawing. */
        bool ChooseDecisionSource(std::span<const DecisionSchemaChoice> sources, Assets::AssetId &asset, const EditorGuiContext &context,
                                  const char *identity, std::string_view emptyLabel) {
            const auto &fonts = context.theme.fonts;
            const auto &empty = context.localization.Get("editor", emptyLabel);
            const auto current = std::ranges::find(sources, asset, &DecisionSchemaChoice::asset);
            int index = current == sources.end() ? 0 : static_cast<int>(current - sources.begin()) + 1;
            const Ui::ComboItemSource choices{.label = [&](int item) {
                return item == 0 ? empty.c_str() : sources[static_cast<std::size_t>(item - 1)].path.c_str();
            }};
            static_cast<void>(Ui::ComboControl(identity, &index, static_cast<int>(sources.size()) + 1, choices, fonts));
            asset = index == 0 ? Assets::AssetId{} : sources[static_cast<std::size_t>(index - 1)].asset;
            return index > 0;
        }

        /** @brief Selects the registered saved Blackboard for a new Decision graph. */
        bool ChooseDecisionSchema(std::span<const DecisionSchemaChoice> schemas, Assets::AssetId &asset, const EditorGuiContext &context,
                                  const char *identity) {
            Ui::FieldLabel(context.localization.Get("editor", "workspace.decision_graph.create_schema").c_str(), context.theme.fonts);
            return ChooseDecisionSource(schemas, asset, context, identity, "workspace.decision_graph.create_select_schema");
        }

        /** @brief Picks a clean opened schema for the selected registered asset. Save-time validation still owns publication. */
        const BlackboardSchemaDocumentSnapshot *FindCreationSchema(std::span<const BlackboardWorkspaceDocument> documents,
                                                                   Assets::AssetId asset) {
            const BlackboardSchemaDocumentSnapshot *matched{};
            for (const auto &document : documents) {
                const auto &snapshot = document.snapshot;
                if (!snapshot.source || snapshot.source->asset != asset || !snapshot.schema || !snapshot.sourceDigest || snapshot.dirty ||
                    snapshot.conflict)
                    continue;
                if (matched)
                    return nullptr;
                matched = &snapshot;
            }
            return matched;
        }

        /** @brief Uses the shared Decision palette and projects its visible selection into the modal submission. */
        void ChooseDecisionTask(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view,
                                const BlackboardSchemaDocumentSnapshot *schema, const EditorGuiContext &context, bool &textInputOwned) {
            auto &draft = state.createTaskDecision;
            DrawDecisionPackageTrustRequired(view.packageTrustRequired, context);
            const DecisionTaskPaletteCatalog catalog{
                .choices = view.taskChoices,
                .revision = view.taskCatalogRevision,
                .providers = view.providers,
                .schema = schema ? schema->schema.get() : nullptr,
                .family = draft.family,
            };
            const auto *selected = DrawDecisionTaskPalette(catalog, state.initialTaskPalette, context, textInputOwned);
            const bool queryTask = selected && selected->queryOutput;
            if (!queryTask) {
                draft.queryOutput.reset();
            } else if (draft.task != selected->type || draft.provider != selected->provider || draft.version != selected->version ||
                       !draft.queryOutput) {
                draft.queryOutput.emplace();
            }
            draft.task = selected ? selected->type : AI::DecisionNodeTypeId{};
            draft.provider = selected ? selected->provider : AI::DecisionProviderId{};
            draft.version = selected ? selected->version : 0;
        }

        /** @brief Draws the exact reviewed key set and keeps partially authored bindings unconfirmed. */
        void ChooseInitialTreeQuery(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view,
                                    const AssetBrowserCommandSink &emit, const EditorGuiContext &context, bool &textInputOwned) {
            auto &draft = state.createTaskDecision;
            if (!draft.queryOutput)
                return;
            auto &output = *draft.queryOutput;
            const auto &fonts = context.theme.fonts;
            const auto text = [&](std::string_view key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            const auto priorQuery = output.query;
            const bool hasQuery =
                ChooseDecisionSource(view.queries, output.query, context, "##NewTreeQuerySource", "workspace.decision_graph.select_query");
            const InitialTreeQueryReviewRequest selection{draft.schema,
                                                          output.query,
                                                          {draft.task, draft.provider, draft.version, draft.catalogRevision}};
            if (Ui::Button({.label = text("workspace.decision_graph.review_query").c_str(),
                            .enabled = draft.schema.IsValid() && hasQuery && draft.catalogRevision == view.taskCatalogRevision,
                            .font = fonts.sans}))
                emit(selection);

            const auto *review = view.initialTreeQueryReview;
            if (!hasQuery || !review || review->request != selection) {
                output.reviewedSources.reset();
                output.key = {};
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.palette_query_requires_wiring"),
                                Theme::Muted(), fonts);
                return;
            }
            if (priorQuery != output.query || !output.reviewedSources || output.reviewedSources->schema != review->sources.schema ||
                output.reviewedSources->query != review->sources.query)
                output.key = {};
            output.reviewedSources = review->sources;
            if (review->keys.empty()) {
                output.key = {};
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.no_query_keys"), Theme::Muted(), fonts);
                return;
            }
            Ui::FieldLabel(text("workspace.decision_graph.query_output_key").c_str(), fonts);
            const auto key = std::ranges::find(review->keys, output.key, &std::pair<AI::BlackboardKeyId, std::string>::first);
            int index = key == review->keys.end() ? 0 : static_cast<int>(key - review->keys.begin()) + 1;
            const Ui::ComboItemSource choices{.label = [&](int item) {
                return item == 0 ? text("workspace.decision_graph.select_query_key").c_str()
                                 : review->keys[static_cast<std::size_t>(item - 1)].second.c_str();
            }};
            static_cast<void>(Ui::ComboControl("##NewTreeQueryKey", &index, static_cast<int>(review->keys.size()) + 1, choices, fonts));
            output.key = index == 0 ? AI::BlackboardKeyId{} : review->keys[static_cast<std::size_t>(index - 1)].first;
            Ui::FieldLabel(text("workspace.decision_graph.query_timeout").c_str(), fonts);
            auto &value = state.initialQueryTimeout;
            static_cast<void>(Ui::InputTextControl("##NewTreeQueryTimeout", value, 11, fonts));
            textInputOwned = textInputOwned || ImGui::IsItemActive();
            std::uint32_t timeout{};
            const auto *end = value.data() + value.size();
            const auto parsed = std::from_chars(value.data(), end, timeout);
            output.timeoutTicks = parsed.ec == std::errc{} && parsed.ptr == end ? timeout : 0;
        }

        /** @brief Offers only single scalar keys and resets a selection that is absent from the current schema. */
        AI::BlackboardKeyId PickUtilityScoreKey(const std::span<const BlackboardSchemaRow> rows, const AI::BlackboardKeyId current,
                                                const EditorGuiContext &context) {
            const auto &fonts = context.theme.fonts;
            std::array<const BlackboardSchemaRow *, AI::MaximumBlackboardKeys + 1> options{};
            int count{1};
            int index{};
            for (const auto &row : rows) {
                if (row.descriptor.kind != AI::BlackboardValueKind::Scalar ||
                    row.descriptor.cardinality != AI::BlackboardValueCardinality::Scalar)
                    continue;
                if (static_cast<std::size_t>(count) == options.size())
                    break;
                if (row.descriptor.key == current)
                    index = count;
                options[static_cast<std::size_t>(count++)] = &row;
            }
            Ui::FieldLabel(context.localization.Get("editor", "workspace.decision_graph.scoring_key").c_str(), fonts);
            const auto &empty = context.localization.Get("editor", "workspace.decision_graph.select_scoring_key");
            std::array<char, 32> idBuffer{};
            const Ui::ComboItemSource choices{.label = [&](int item) -> const char * {
                const auto *row = options[static_cast<std::size_t>(item)];
                if (!row)
                    return empty.c_str();
                if (row->displayName)
                    return row->displayName->c_str();
                const auto converted = std::to_chars(idBuffer.data(), idBuffer.data() + idBuffer.size() - 1, row->descriptor.key.Value());
                *converted.ptr = char{};
                return idBuffer.data();
            }};
            (void)Ui::ComboControl("##NewUtilityScoreKey", &index, count, choices, fonts);
            const auto *selected = options[static_cast<std::size_t>(index)];
            return selected ? selected->descriptor.key : AI::BlackboardKeyId{};
        }

        /** @brief Draws Utility scoring keys from a clean opened Blackboard, whose durable version is rechecked on commit. */
        void ChooseUtilityScore(AssetBrowserInteractionState &state, const BlackboardSchemaDocumentSnapshot *source,
                                const EditorGuiContext &context) {
            auto &draft = state.createTaskDecision;
            if (!draft.score)
                return;
            auto &score = *draft.score;
            const auto &fonts = context.theme.fonts;
            const auto text = [&](std::string_view key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            if (!source) {
                score.key = {};
                score.schemaSource = {};
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, text("workspace.decision_graph.open_scoring_schema"), Theme::Muted(),
                                fonts);
                return;
            }
            score.schemaSource = *source->sourceDigest;
            score.key = PickUtilityScoreKey(source->source->rows, score.key, context);
            Ui::FieldLabel(text("workspace.decision_graph.score_minimum").c_str(), fonts);
            Ui::InputFloatControl("##UtilityScoreMinimum", &state.utilityMinimum, fonts);
            Ui::FieldLabel(text("workspace.decision_graph.score_maximum").c_str(), fonts);
            Ui::InputFloatControl("##UtilityScoreMaximum", &state.utilityMaximum, fonts);
            score.minimum = state.utilityMinimum;
            score.maximum = state.utilityMaximum;
        }

        void DrawCreateTaskDecisionPopup(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view,
                                         const AssetBrowserCommandSink &emit, const EditorGuiContext &context, bool &textInputOwned) {
            constexpr const char *popupId = "##ContentBrowserCreateTaskDecision";
            if (state.openCreateTaskDecision) {
                ImGui::OpenPopup(popupId);
                state.openCreateTaskDecision = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float width = std::max(160.0F, std::min(460.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({width, 0.0F}, {width, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                auto &draft = state.createTaskDecision;
                const auto &fonts = context.theme.fonts;
                const auto text = [&](std::string_view key) -> const std::string & {
                    return context.localization.Get("editor", key);
                };
                DrawModalHeading(text(draft.family == AI::DecisionPlanKind::Utility ? "workspace.decision_graph.new_utility"
                                                                                    : "workspace.decision_graph.new_tree"),
                                 context);
                Ui::FieldLabel(text("workspace.decision_graph.create_name").c_str(), fonts);
                static_cast<void>(Ui::InputTextControl("##NewTaskDecisionName", draft.name,
                                                       AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes + 1, fonts));
                const bool schemaSelected = ChooseDecisionSchema(view.decisionSchemas, draft.schema, context, "##NewTaskDecisionSchema");
                const auto *schema = FindCreationSchema(view.blackboards, draft.schema);
                ChooseDecisionTask(state, view, schema, context, textInputOwned);
                ChooseInitialTreeQuery(state, view, emit, context, textInputOwned);
                ChooseUtilityScore(state, schema, context);
                const bool current = draft.catalogRevision == view.taskCatalogRevision;
                if (!current)
                    Ui::ErrorText(text("workspace.decision_graph.catalog_changed").c_str(), fonts);
                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({.label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .font = fonts.sans}))
                    ImGui::CloseCurrentPopup();
                ImGui::SameLine();
                if (Ui::Button({.label = text("workspace.decision_graph.create_task_graph").c_str(),
                                .variant = Ui::ButtonVariant::Primary,
                                .enabled = current && schemaSelected && AssetBrowserInteractionSession::CanConfirmTaskDecision(draft),
                                .font = fonts.sans})) {
                    if (auto confirmed = AssetBrowserInteractionSession::ConfirmTaskDecision(draft)) {
                        emit(std::move(*confirmed));
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        void DrawCreateStateMachinePopup(AssetBrowserInteractionState &state, std::span<const DecisionSchemaChoice> schemas,
                                         const AssetBrowserCommandSink &emit, const EditorGuiContext &context) {
            constexpr const char *popupId = "##ContentBrowserCreateStateMachine";
            if (state.openCreateStateMachine) {
                ImGui::OpenPopup(popupId);
                state.openCreateStateMachine = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float width = std::max(160.0F, std::min(460.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({width, 0.0F}, {width, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                const auto text = [&](std::string_view key) -> const std::string & {
                    return context.localization.Get("editor", key);
                };
                auto &draft = state.createStateMachine;
                const auto &fonts = context.theme.fonts;
                DrawModalHeading(text("workspace.decision_graph.create_title"), context);
                Ui::FieldLabel(text("workspace.decision_graph.create_name").c_str(), fonts);
                static_cast<void>(Ui::InputTextControl("##NewStateMachineName", draft.name,
                                                       AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes + 1, fonts));
                const bool schemaSelected = ChooseDecisionSchema(schemas, draft.schema, context, "##NewStateMachineSchema");
                Ui::FieldLabel(text("workspace.decision_graph.create_outcome").c_str(), fonts);
                const std::array labels{text("workspace.decision_graph.succeeded").c_str(),
                                        text("workspace.decision_graph.failed").c_str()};
                int outcome = draft.outcome == AI::DecisionStateTerminal::Failed ? 1 : 0;
                if (Ui::ComboControl("##NewStateMachineOutcome", &outcome, labels.data(), static_cast<int>(labels.size()), fonts))
                    draft.outcome = outcome == 0 ? AI::DecisionStateTerminal::Succeeded : AI::DecisionStateTerminal::Failed;
                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({.label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .font = fonts.sans}))
                    ImGui::CloseCurrentPopup();
                ImGui::SameLine();
                if (Ui::Button({.label = text("workspace.decision_graph.create_confirm").c_str(),
                                .variant = Ui::ButtonVariant::Primary,
                                .enabled = schemaSelected && AssetBrowserInteractionSession::CanConfirmStateMachine(draft),
                                .font = fonts.sans})) {
                    if (auto confirmed = AssetBrowserInteractionSession::ConfirmStateMachine(draft)) {
                        emit(std::move(*confirmed));
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        void DrawCreateBlackboardPopup(AssetBrowserInteractionState &state, const AssetBrowserCommandSink &emit,
                                       const EditorGuiContext &context, bool &textInputOwned) {
            constexpr const char *popupId = "##ContentBrowserCreateBlackboard";
            if (state.openCreateBlackboard) {
                ImGui::OpenPopup(popupId);
                state.openCreateBlackboard = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float width = std::max(160.0F, std::min(460.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({width, 0.0F}, {width, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                const auto text = [&](std::string_view key) -> const std::string & {
                    return context.localization.Get("editor", key);
                };
                auto &draft = state.createBlackboard;
                const auto &fonts = context.theme.fonts;
                DrawModalHeading(text("workspace.blackboard.create_title"), context);
                const auto name = [&](const char *id, std::string_view caption, std::string &value) {
                    Ui::FieldLabel(text(caption).c_str(), fonts);
                    static_cast<void>(Ui::InputTextControl(id, value, AI::BlackboardSchemaAuthoringRow::MaximumLabelBytes + 1, fonts));
                };
                name("##NewBlackboardName", "workspace.blackboard.create_schema_name", draft.request.name);
                name("##NewBlackboardKey", "workspace.blackboard.create_key_name", draft.request.keyName);
                DrawBlackboardKeyFields({context.localization, fonts, textInputOwned}, draft.request.key, draft.numericDefault,
                                        draft.coordinateDefault, draft.collectionDefaultItem, true);
                if (draft.request.key.presence == AI::BlackboardKeyPresence::Required && !draft.request.key.defaultValue)
                    Ui::ErrorText(text("workspace.blackboard.create_required_default").c_str(), fonts);
                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({.label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .font = fonts.sans}))
                    ImGui::CloseCurrentPopup();
                ImGui::SameLine();
                if (Ui::Button({.label = text("workspace.blackboard.create_confirm").c_str(),
                                .variant = Ui::ButtonVariant::Primary,
                                .enabled = AssetBrowserInteractionSession::CanConfirmCreateBlackboard(draft),
                                .font = fonts.sans})) {
                    if (auto confirmed = AssetBrowserInteractionSession::ConfirmCreateBlackboard(draft)) {
                        emit(std::move(*confirmed));
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }

        void DrawCreateQueryGenerator(EnvironmentQueryCreationDraft &draft, const EditorGuiContext &context) {
            constexpr std::array keys{"workspace.environment_query.lattice_points", "workspace.environment_query.authored_points",
                                      "workspace.environment_query.surface_points", "workspace.environment_query.perceived_actors"};
            const auto text = [&](std::string_view key) -> const std::string & {
                return context.localization.Get("editor", key);
            };
            const auto selected = draft.perceivedActors ? keys.size() - 1 : static_cast<std::size_t>(draft.pointGenerator);
            Ui::FieldLabel(text("workspace.environment_query.generator").c_str(), context.theme.fonts);
            if (!ImGui::BeginCombo("##NewQueryGenerator", text(keys[selected]).c_str()))
                return;
            for (std::size_t index = 0; index < keys.size(); ++index) {
                if (ImGui::Selectable(text(keys[index]).c_str(), index == selected)) {
                    draft.perceivedActors = index == keys.size() - 1;
                    if (!draft.perceivedActors)
                        draft.pointGenerator = static_cast<EnvironmentQueryPointGenerator>(index);
                }
            }
            ImGui::EndCombo();
        }

        void DrawCreateQueryPopup(AssetBrowserInteractionState &state, const AssetBrowserCommandSink &emit,
                                  const EditorGuiContext &context) {
            constexpr const char *popupId = "##ContentBrowserCreateEnvironmentQuery";
            if (state.openCreateQuery) {
                ImGui::OpenPopup(popupId);
                state.openCreateQuery = false;
            }
            const ImGuiViewport *viewport = ImGui::GetMainViewport();
            const float width = std::max(160.0F, std::min(460.0F, viewport->WorkSize.x - 32.0F));
            ImGui::SetNextWindowPos(viewport->GetWorkCenter(), ImGuiCond_Appearing, {0.5F, 0.5F});
            ImGui::SetNextWindowSizeConstraints({width, 0.0F}, {width, viewport->WorkSize.y - 48.0F});
            PushModalStyle();
            if (ImGui::BeginPopupModal(popupId, nullptr,
                                       ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoTitleBar |
                                           ImGuiWindowFlags_NoSavedSettings)) {
                const auto text = [&](std::string_view key) -> const std::string & {
                    return context.localization.Get("editor", key);
                };
                const auto &fonts = context.theme.fonts;
                auto &draft = state.createQuery;
                DrawModalHeading(text("workspace.environment_query.create_title"), context);
                Ui::FieldLabel(text("workspace.environment_query.create_name").c_str(), fonts);
                static_cast<void>(Ui::InputTextControl("##NewQueryName", draft.name.data(), draft.name.size(), fonts));
                const auto integer = [&](const char *identity, std::string_view label, int &value) {
                    Ui::FieldLabel(text(label).c_str(), fonts);
                    Ui::InputIntControl(identity, &value, fonts);
                };
                DrawCreateQueryGenerator(draft, context);
                integer("##NewQueryMaximum", "workspace.environment_query.create_limit", draft.maximumResults);
                if (draft.perceivedActors) {
                    static_cast<void>(
                        Ui::CheckboxControl(text("workspace.environment_query.currently_sensed").c_str(), &draft.currentlySensed, fonts));
                } else {
                    if (draft.pointGenerator == EnvironmentQueryPointGenerator::Lattice) {
                        integer("##NewQueryStep", "workspace.environment_query.create_step", draft.stepMillimeters);
                        integer("##NewQueryOuter", "workspace.environment_query.create_outer", draft.outerSteps);
                        static_cast<void>(
                            Ui::CheckboxControl(text("workspace.environment_query.create_annulus").c_str(), &draft.annulus, fonts));
                        if (draft.annulus)
                            integer("##NewQueryInner", "workspace.environment_query.create_inner", draft.innerSteps);
                    }
                    static_cast<void>(
                        Ui::CheckboxControl(text("workspace.environment_query.create_distance").c_str(), &draft.distance, fonts));
                    if (draft.distance) {
                        integer("##NewQueryRadius", "workspace.environment_query.create_radius", draft.radiusMillimeters);
                        static_cast<void>(Ui::CheckboxControl(text("workspace.environment_query.create_prefer_nearer").c_str(),
                                                              &draft.preferNearer, fonts));
                    }
                }
                ImGui::Dummy({0.0F, 12.0F});
                if (Ui::Button({.label = AssetBrowserText.Text(context.localization, "action.cancel").c_str(),
                                .variant = Ui::ButtonVariant::Secondary,
                                .font = fonts.sans}))
                    ImGui::CloseCurrentPopup();
                ImGui::SameLine();
                if (Ui::Button({.label = text("workspace.environment_query.create_confirm").c_str(),
                                .variant = Ui::ButtonVariant::Primary,
                                .enabled = AssetBrowserInteractionSession::CanConfirmCreateQuery(draft),
                                .font = fonts.sans})) {
                    if (auto confirmed = AssetBrowserInteractionSession::ConfirmCreateQuery(draft)) {
                        emit(std::move(*confirmed));
                        ImGui::CloseCurrentPopup();
                    }
                }
                ImGui::EndPopup();
            }
            PopModalStyle();
        }
    }  // namespace

    /** @copydoc DrawAssetBrowserDialogs */
    void DrawAssetBrowserDialogs(AssetBrowserInteractionState &state, const AssetBrowserDialogsView &view,
                                 const AssetBrowserCommandSink &emit, const EditorGuiContext &context, bool &textInputOwned) {
        DrawInfoPopup(state, context);
        DrawRenamePopup(state, emit, context);
        DrawDeletePopup(state, emit, context);
        DrawCreateEntryPopup(state, view.currentDirectory, emit, context);
        DrawCreateStateMachinePopup(state, view.decisionSchemas, emit, context);
        DrawCreateTaskDecisionPopup(state, view, emit, context, textInputOwned);
        DrawCreateBlackboardPopup(state, emit, context, textInputOwned);
        DrawCreateQueryPopup(state, emit, context);
    }
}  // namespace Horo::Editor
