#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/commands/AssetBrowserActions.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "editor/screens/workspace/ai/AiAssetPresentation.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserLabels.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/AssetBrowserView.h"
#include "editor/screens/workspace/panels/global_dock/panes/asset_browser/grid/AssetBrowserInteractionSession.h"

#include <algorithm>
#include <cfloat>
#include <filesystem>
#include <ranges>
#include <string>

namespace Horo::Editor {
    namespace {
        /** @brief Offers bounded workspace history without resolving paths or reading metadata in the UI. */
        void DrawRecentAiAssets(const AssetBrowserView &viewModel, const EditorGuiContext &context, const AssetBrowserCommandSink &emit) {
            if (viewModel.recentAiAssets.empty() ||
                !Ui::BeginContextSubmenu(AssetBrowserText.Text(context.localization, "action.recent_ai").c_str(), context.theme.fonts,
                                         "location.history"))
                return;
            for (const auto &asset : viewModel.recentAiAssets) {
                const auto *presentation = FindAiAssetPresentation(asset.type.Value());
                if (!presentation)
                    continue;
                const std::string label = asset.path + "###recent_ai_" + asset.asset.ToString();
                if (Ui::ContextMenuItem(label.c_str(), nullptr, context.theme.fonts, Ui::ContextMenuItemTone::Normal,
                                        Ui::UiIconRegistry::Token(presentation->icon), asset.available))
                    emit(AssetBrowserRecentRequest{asset.asset});
            }
            Ui::EndContextSubmenu();
        }

        void DrawPasteAction(const std::filesystem::path &destination, const ContentBrowserClipboardMode clipboardMode,
                             const EditorGuiContext &context, const AssetBrowserCommandSink &emit) {
            const ILocalizationService &localization = context.localization;
            ImGui::BeginDisabled(clipboardMode == ContentBrowserClipboardMode::None);
            const bool activated =
                Ui::ContextMenuItem(AssetBrowserText
                                        .Text(localization,
                                              clipboardMode == ContentBrowserClipboardMode::Move ? "action.move_here" : "action.paste_here")
                                        .c_str(),
                                    "Ctrl+V", context.theme.fonts, Ui::ContextMenuItemTone::Normal, "action.paste");
            ImGui::EndDisabled();
            if (activated)
                emit(AssetBrowserInteractionSession::Paste(destination.string()));
        }

        void DrawAssetClipboardActions(const ContentBrowserEntry &entry, const EditorGuiContext &context,
                                       const AssetBrowserCommandSink &emit) {
            using enum Ui::ContextMenuItemTone;
            const ILocalizationService &localization = context.localization;
            if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.duplicate").c_str(), "Ctrl+D", context.theme.fonts, Normal,
                                    "action.duplicate"))
                emit(AssetBrowserInteractionSession::Duplicate(entry.absolutePath));
            if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.copy").c_str(), "Ctrl+C", context.theme.fonts, Normal,
                                    "action.copy"))
                emit(AssetBrowserInteractionSession::Copy(entry.absolutePath));
            if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.cut").c_str(), "Ctrl+X", context.theme.fonts, Normal,
                                    "action.cut"))
                emit(AssetBrowserInteractionSession::Cut(entry.absolutePath));
        }

        void DrawDirectoryActions(const ContentBrowserEntry &entry, const AssetBrowserView &viewModel, const AssetBrowserCommandSink &emit,
                                  const EditorGuiContext &context) {
            DrawPasteAction(entry.absolutePath, viewModel.clipboard.mode, context, emit);
            if (const ILocalizationService &localization = context.localization;
                Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.import_here").c_str(), nullptr, context.theme.fonts,
                                    Ui::ContextMenuItemTone::Normal, "action.import"))
                emit(AssetBrowserInteractionSession::ImportHere(entry.absolutePath));
            Ui::ContextMenuSeparator();
        }

        void DrawAssetEntrySpecificActions(const ContentBrowserEntry &entry, const AssetBrowserCommandSink &emit,
                                           const EditorGuiContext &context) {
            if (entry.kind != ContentBrowserEntryKind::Asset)
                return;
            const ILocalizationService &localization = context.localization;
            if (std::filesystem::path{entry.absolutePath}.extension() == ".horo_script" &&
                Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.open_external_ide").c_str(), nullptr, context.theme.fonts,
                                    Ui::ContextMenuItemTone::Normal, "action.open")) {
                emit(SourceOpenRequest{
                    .path = entry.absolutePath,
                    .origin = SourceOpenOrigin::AssetActivation,
                    .mode = SourceOpenMode::AllowExternalFallback,
                });
            }
            ImGui::BeginDisabled(!entry.canReimport);
            if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.reimport").c_str(), nullptr, context.theme.fonts,
                                    Ui::ContextMenuItemTone::Normal, "action.refresh"))
                emit(AssetBrowserInteractionSession::Reimport(entry.absolutePath));
            ImGui::EndDisabled();
        }

        constexpr std::string_view CreateSequenceKey = "action.create_sequence";
        constexpr std::string_view CreateBlackboardKey = "action.create_blackboard";
        constexpr std::string_view CreateQueryKey = "action.create_environment_query";
        constexpr std::string_view CreateMachineKey = "action.create_state_machine";
        constexpr std::string_view CreateTreeKey = "action.create_behavior_tree";
        constexpr std::string_view CreateUtilityKey = "action.create_utility";

        /** @brief Sizes the menu from the labels eligible in the current directory. */
        [[nodiscard]] float BackgroundMenuWidth(const AssetBrowserView &view, const EditorGuiContext &context) {
            struct MenuLabel {
                std::string_view key;
                bool visible{true};
            };

            const MenuLabel labels[] = {{"action.paste_here"},
                                        {"action.move_here"},
                                        {"action.create_folder"},
                                        {CreateSequenceKey, view.canCreateSequence},
                                        {CreateBlackboardKey, view.canCreateBlackboard},
                                        {CreateQueryKey, view.canCreateQuery},
                                        {CreateMachineKey, view.canCreateStateMachine},
                                        {CreateTreeKey, view.canCreateTask || view.canCreateQueryTree},
                                        {CreateUtilityKey, view.canCreateTask},
                                        {"action.create_lua_behavior"},
                                        {"action.create_native_behavior"},
                                        {"action.import_here"},
                                        {"action.refresh"},
                                        {"action.recent_ai", !view.recentAiAssets.empty()}};
            float widestLabel = 0.0F;
            for (const auto &[key, visible] : labels) {
                if (!visible)
                    continue;
                const std::string &label = AssetBrowserText.Text(context.localization, key);
                const float width = context.theme.fonts.sans->CalcTextSizeA(Theme::TextPx::Label(), FLT_MAX, 0.0F, label.c_str()).x;
                widestLabel = std::max(widestLabel, width);
            }
            return std::clamp(widestLabel + Ui::ScaledLayoutValue(64.0F), Ui::ScaledLayoutValue(176.0F), Ui::ScaledLayoutValue(340.0F));
        }

        /** @brief Draws the directory's creation actions in menu order. */
        void DrawCreationActions(const AssetBrowserView &view, AssetBrowserInteractionSession &session, const EditorGuiContext &context) {
            const auto create = [&](const std::string_view key, const std::string_view id) {
                std::string label = AssetBrowserText.Text(context.localization, key);
                label += id;
                return Ui::ContextMenuItem(label.c_str(), nullptr, context.theme.fonts, Ui::ContextMenuItemTone::Normal, "action.create");
            };
            const auto &directory = view.directory.absoluteCurrentPath;
            const auto createTask = [&](const std::string_view key, const AI::DecisionPlanKind kind) {
                const bool available = view.canCreateTask || (view.canCreateQueryTree && kind == AI::DecisionPlanKind::BehaviorTree);
                if (available && Ui::ContextMenuItem(AssetBrowserText.Text(context.localization, key).c_str(), nullptr, context.theme.fonts,
                                                     Ui::ContextMenuItemTone::Normal, "action.create"))
                    session.OpenCreateTaskDecision(directory, kind, view.taskCatalogRevision);
            };
            if (create("action.create_folder", "###content_browser_action_create_folder"))
                session.OpenCreateFolder();
            if (view.canCreateSequence && create(CreateSequenceKey, "###content_browser_create_sequence"))
                session.OpenCreateSequence(directory);
            if (view.canCreateBlackboard && create(CreateBlackboardKey, "###content_browser_create_blackboard"))
                session.OpenCreateBlackboard(directory);
            if (view.canCreateStateMachine && create(CreateMachineKey, "###content_browser_create_state_machine"))
                session.OpenCreateStateMachine(directory);
            createTask(CreateTreeKey, AI::DecisionPlanKind::BehaviorTree);
            createTask(CreateUtilityKey, AI::DecisionPlanKind::Utility);
            if (view.canCreateQuery && create(CreateQueryKey, "###content_browser_create_environment_query"))
                session.OpenCreateQuery(directory);
        }
    }  // namespace

    /** @copydoc DrawAssetBrowserBackgroundActions */
    void DrawAssetBrowserBackgroundActions(const AssetBrowserView &viewModel, AssetBrowserInteractionSession &interactionSession,
                                           const AssetBrowserCommandSink &emit, const EditorGuiContext &context) {
        const ILocalizationService &localization = context.localization;
        const auto &directory = viewModel.directory;
        ImGui::SetNextWindowSize({BackgroundMenuWidth(viewModel, context), 0.0F});
        if (!Ui::BeginContextWindowMenu("##ContentBrowserBackgroundMenu"))
            return;

        DrawPasteAction(directory.absoluteCurrentPath, viewModel.clipboard.mode, context, emit);
        DrawRecentAiAssets(viewModel, context, emit);
        Ui::ContextMenuSeparator();
        DrawCreationActions(viewModel, interactionSession, context);
        if (Ui::ContextMenuItem((AssetBrowserText.Text(localization, "action.create_lua_behavior") +
                                 "###content_browser_create_lua_behavior")
                                    .c_str(),
                                nullptr, context.theme.fonts, Ui::ContextMenuItemTone::Normal, "action.create_lua_behavior")) {
            emit(AssetBrowserPathRequest{AssetBrowserPathRequest::Action::CreateLuaBehavior, directory.absoluteCurrentPath});
        }
        if (Ui::ContextMenuItem((AssetBrowserText.Text(localization, "action.create_native_behavior") +
                                 "###content_browser_create_native_behavior")
                                    .c_str(),
                                nullptr, context.theme.fonts, Ui::ContextMenuItemTone::Normal, "action.create_native_behavior")) {
            emit(AssetBrowserPathRequest{AssetBrowserPathRequest::Action::CreateNativeBehavior, directory.absoluteCurrentPath});
        }
        if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.import_here").c_str(), nullptr, context.theme.fonts,
                                Ui::ContextMenuItemTone::Normal, "action.import")) {
            emit(AssetBrowserInteractionSession::ImportHere(directory.absoluteCurrentPath));
        }
        if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.refresh").c_str(), nullptr, context.theme.fonts,
                                Ui::ContextMenuItemTone::Normal, "action.refresh")) {
            emit(AssetBrowserAction::Refresh);
        }
        Ui::EndContextMenu();
    }

    /** @copydoc DrawAssetBrowserEntryActions */
    void DrawAssetBrowserEntryActions(const ContentBrowserEntry &entry, const AssetBrowserView &viewModel,
                                      AssetBrowserInteractionSession &interactionSession, const AssetBrowserCommandSink &emit,
                                      const EditorGuiContext &context) {
        if (!Ui::BeginContextMenu("##ContentBrowserCardMenu"))
            return;

        if (entry.kind == ContentBrowserEntryKind::Asset) {
            DrawAssetClipboardActions(entry, context, emit);
            Ui::ContextMenuSeparator();
        } else {
            DrawDirectoryActions(entry, viewModel, emit, context);
        }
        const ILocalizationService &localization = context.localization;
        if (Ui::ContextMenuItem((AssetBrowserText.Text(localization, "action.rename") + "###content_browser_action_rename").c_str(), "F2",
                                context.theme.fonts, Ui::ContextMenuItemTone::Normal, "action.rename")) {
            interactionSession.OpenRename(entry);
        }
        if (Ui::ContextMenuItem((AssetBrowserText.Text(localization, "action.asset_info") + "###content_browser_action_asset_info").c_str(),
                                nullptr, context.theme.fonts)) {
            interactionSession.OpenInfo(entry);
        }
        DrawAssetEntrySpecificActions(entry, emit, context);
        if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.reveal").c_str(), nullptr, context.theme.fonts)) {
            emit(AssetBrowserInteractionSession::Reveal(entry.absolutePath));
        }
        if (Ui::ContextMenuItem(AssetBrowserText.Text(localization, "action.copy_path").c_str(), nullptr, context.theme.fonts)) {
            ImGui::SetClipboardText(entry.absolutePath.c_str());
        }
        Ui::ContextMenuSeparator();
        if (Ui::ContextMenuItem((AssetBrowserText.Text(localization, "action.delete") + "###content_browser_action_delete").c_str(),
                                "Delete", context.theme.fonts, Ui::ContextMenuItemTone::Danger, "action.delete")) {
            interactionSession.OpenDelete(entry);
        }
        Ui::EndContextMenu();
    }

    /** @copydoc HandleAssetBrowserShortcuts */
    void HandleAssetBrowserShortcuts(const std::vector<std::size_t> &visibleEntries, const AssetBrowserView &viewModel,
                                     AssetBrowserInteractionSession &interactionSession, const AssetBrowserCommandSink &emit) {
        const ImGuiIO &io = ImGui::GetIO();
        if (!ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows) || io.WantTextInput || ImGui::IsAnyItemActive())
            return;

        const AssetBrowserInteractionState &state = interactionSession.State();
        const ContentBrowserDirectory &directory = viewModel.directory;
        const auto selected = std::ranges::find(visibleEntries, state.browse.SelectedPath(), [&directory](const std::size_t entryIndex) {
            return directory.entries[entryIndex].absolutePath;
        });
        const bool selectedAsset = selected != visibleEntries.end() && directory.entries[*selected].kind == ContentBrowserEntryKind::Asset;
        const bool commandModifier = io.KeyCtrl || io.KeySuper;
        if (selected != visibleEntries.end() && ImGui::IsKeyPressed(ImGuiKey_F2))
            interactionSession.OpenRename(directory.entries[*selected]);
        else if (selected != visibleEntries.end() && ImGui::IsKeyPressed(ImGuiKey_Delete))
            interactionSession.OpenDelete(directory.entries[*selected]);
        else if (commandModifier && selectedAsset && ImGui::IsKeyPressed(ImGuiKey_D))
            emit(AssetBrowserInteractionSession::Duplicate(state.browse.SelectedPath()));
        else if (commandModifier && selectedAsset && ImGui::IsKeyPressed(ImGuiKey_C))
            emit(AssetBrowserInteractionSession::Copy(state.browse.SelectedPath()));
        else if (commandModifier && selectedAsset && ImGui::IsKeyPressed(ImGuiKey_X))
            emit(AssetBrowserInteractionSession::Cut(state.browse.SelectedPath()));
        else if (commandModifier && ImGui::IsKeyPressed(ImGuiKey_V) && viewModel.clipboard.mode != ContentBrowserClipboardMode::None)
            emit(AssetBrowserInteractionSession::Paste(directory.absoluteCurrentPath));
        else if (ImGui::IsKeyPressed(ImGuiKey_Escape) && viewModel.clipboard.mode != ContentBrowserClipboardMode::None)
            emit(AssetBrowserAction::CancelClipboard);
    }
}  // namespace Horo::Editor
