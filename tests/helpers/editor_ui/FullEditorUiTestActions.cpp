#include "FullEditorUiTestActions.h"

#include "FullEditorUiTestHost.h"
#include "GlobalDockTabTestSupport.h"
#include "Horo/Editor/AssetImportModal.h"
#include "Horo/Editor/EditorMenuModel.h"
#include "Horo/Editor/EditorModalHost.h"
#include "Horo/Editor/GuiScreenHost.h"
#include "editor/modals/settings/SettingsModalInternal.h"

#include <fstream>
#include <imgui_test_engine/imgui_te_context.h>
#include <ranges>
#include <string>

namespace Horo::Tests::FullEditorActions {
    void CreateRootBox(UiScenarioPipe &pipeline) {
        pipeline.Step("Create a Box from the hierarchy root menu", [](ImGuiTestContext &ui) {
            ui.ItemClick("**/##HierarchyRootDrop", ImGuiMouseButton_Right);
            ui.SetRef("//$FOCUSED");
            ui.ItemClick("###hierarchy_create_root");
            ui.Yield();
            ui.ItemClick("//**/###hierarchy_create_workspace.create.group.objects_3d");
            ui.Yield();
            ui.ItemClick("//**/###hierarchy_create_primitive.mesh.box");
        });
        pipeline.Step("Observe the created object across the workspace", [](ImGuiTestContext &ui) {
            IM_CHECK(ui.ItemInfo("//**/##hierarchy_object_row").ID != 0);
        });
    }

    void ExerciseHierarchyEdits(UiScenarioPipe &pipeline) {
        pipeline.Step("Duplicate the authored hierarchy object", [](ImGuiTestContext &ui) {
            ui.ItemClick("//**/##hierarchy_object_row", ImGuiMouseButton_Right);
            ui.SetRef("//$FOCUSED");
            ui.ItemClick("###hierarchy_action_duplicate");
            ui.Yield();
        });
        pipeline.Step("Rename a hierarchy object", [](ImGuiTestContext &ui) {
            ui.ItemClick("//**/##hierarchy_object_row", ImGuiMouseButton_Right);
            ui.SetRef("//$FOCUSED");
            ui.ItemClick("###hierarchy_action_rename");
            ui.Yield();
            ui.ItemInputValue("//**/##Rename", "RenamedBox");
            ui.KeyPress(ImGuiKey_Enter);
            ui.Yield();
        });
        pipeline.Step("Delete a hierarchy object", [](ImGuiTestContext &ui) {
            ui.ItemClick("//**/##hierarchy_object_row", ImGuiMouseButton_Right);
            ui.SetRef("//$FOCUSED");
            ui.ItemClick("###hierarchy_action_delete");
            ui.Yield();
        });
    }

    void ExerciseInspectorComponents(UiScenarioPipe &pipeline) {
        pipeline.Step("Add every built-in optional component through the Inspector", [](ImGuiTestContext &ui) {
            ui.ItemClick("//**/##hierarchy_object_row");
            ui.Yield();
            if (!ui.ItemExists("//**/###InspectorAddComponent")) {
                ui.ItemClick("//**/horo.inspector/##ActivityItem");
                ui.Yield();
            }
            IM_CHECK(ui.ItemExists("//**/###InspectorAddComponent"));
            struct ComponentItem {
                const char *category;
                const char *item;
            };
            constexpr ComponentItem componentItems[]{
                {"workspace.inspector.add_rendering", "component.camera"},
                {"workspace.inspector.add_rendering", "component.light"},
                {"workspace.inspector.add_gameplay", "component.trigger_volume"},
                {"workspace.inspector.add_audio", "component.audio_source"},
            };
            for (const auto &entry : componentItems) {
                ui.ItemClick("//**/###InspectorAddComponent");
                ui.ItemClick(("//**/###" + std::string{entry.category}).c_str());
                ui.ItemClick(("//**/###" + std::string{entry.item}).c_str());
                ui.Yield();
            }

            ui.MouseMove("//**/###InspectorAddComponent");
            ui.MouseWheelY(100.0F);
            ui.Yield();

            const auto selectComboOption = [&ui](const char *combo, const int option) {
                ui.ItemClick(combo);
                ui.ItemClick(("//**/###combo_option_" + std::to_string(option)).c_str());
                ui.Yield();
            };
            selectComboOption("//**/###camera_projection", 1);
            ui.MouseMove("//**/###camera_projection");
            ui.MouseWheelY(-2.0F);
            ui.Yield();
            selectComboOption("//**/###light_kind", 2);
        });
    }

    void SelectOrthographicProjection(UiScenarioPipe &pipeline, FullEditorUiTestHost &editor) {
        pipeline.Step("Choose Orthographic projection", [](ImGuiTestContext &ui) {
            ui.ItemClick("//**/Combo#####Projection");
            ui.ItemClick("//**/###combo_option_1");
        });
        pipeline.Step("Observe projection through the shared viewport handoff", [&editor](ImGuiTestContext &) {
            IM_CHECK(editor.ViewportProjection() == Runtime::CameraProjection::Orthographic);
        });
    }

    namespace {
        void AddGlobalDockSteps(UiScenarioPipe &pipeline) {
            pipeline.Step("Exercise every global dock pane", [](ImGuiTestContext &ui) {
                using Editor::GlobalDockTab;
                if (!ui.ItemExists(GlobalDockTabItemPath(GlobalDockTab::Assets).c_str())) {
                    ui.ItemClick("//**/horo.global_dock/##ActivityItem");
                    ui.Yield();
                }
                const auto selectTab = [&ui](const GlobalDockTab tab) {
                    ui.ItemClick(GlobalDockTabItemPath(tab).c_str());
                    ui.Yield();
                };
                for (const auto tab : Editor::DefaultGlobalDockTabs() | std::views::drop(1))
                    selectTab(tab);
                selectTab(GlobalDockTab::Assets);
            });
        }

        void AddMenuRoutingStep(UiScenarioPipe &pipeline, FullEditorUiTestHost &editor) {
            pipeline.Step("Exercise workspace menu routing and retain the dirty scene", [&editor](ImGuiTestContext &ui) {
                const auto dispatch = [&editor, &ui](Editor::EditorMenuInvocation invocation) {
                    editor.DispatchMenuInvocationOnNextFrame(std::move(invocation));
                    ui.Yield();
                };
                dispatch({Editor::EditorMenuAction::SaveScene, std::nullopt});
                dispatch({Editor::EditorMenuAction::Undo, std::nullopt});
                dispatch({Editor::EditorMenuAction::Redo, std::nullopt});
                dispatch({Editor::EditorMenuAction::CreatePrimitive, Runtime::PrimitiveId{"primitive.mesh.sphere"}});
                dispatch({Editor::EditorMenuAction::None, std::nullopt});

                dispatch({Editor::EditorMenuAction::OpenProject, std::nullopt});
                IM_CHECK(ui.ItemExists("//**/LeaveConfirmation"));
                ui.KeyPress(ImGuiKey_Escape);
                ui.Yield();
                IM_CHECK(editor.ActiveRoute() == Editor::GuiRouteKind::EditorWorkspace);
            });
        }

        /** @brief Waits for the asset card and opens one of its context actions. */
        void OpenAssetCardAction(ImGuiTestContext &ui, const char *actionPath) {
            for (int frame = 0; frame < 30 && !ui.ItemExists("//**/##AssetCard"); ++frame)
                ui.Yield();
            IM_CHECK(ui.ItemExists("//**/##AssetCard"));
            ui.ItemClick("//**/##AssetCard", ImGuiMouseButton_Right);
            ui.ItemClick(actionPath);
            ui.Yield();
        }

        void AddContentBrowserStep(UiScenarioPipe &pipeline) {
            pipeline.Step("Create and navigate an Asset Browser folder", [](ImGuiTestContext &ui) {
                constexpr auto assets = Editor::GlobalDockTab::Assets;
                if (!ui.ItemExists(GlobalDockTabItemPath(assets).c_str())) {
                    ui.ItemClick("//**/horo.global_dock/##ActivityItem");
                    ui.Yield();
                }
                const char *dockPath = "//##DockBottom";
                ImGuiTestItemInfo dock = ui.WindowInfo(dockPath, ImGuiTestOpFlags_NoError);
                if (dock.Window == nullptr) {
                    dockPath = "//##DockBottomLeft";
                    dock = ui.WindowInfo(dockPath, ImGuiTestOpFlags_NoError);
                }
                if (dock.Window == nullptr) {
                    dockPath = "//##DockBottomRight";
                    dock = ui.WindowInfo(dockPath, ImGuiTestOpFlags_NoError);
                }
                IM_CHECK(dock.Window != nullptr);
                const std::string dockScope{dockPath};
                ui.ItemClick(GlobalDockTabItemPath(assets, dockScope + "/**").c_str());
                ui.Yield();

                ui.MouseMoveToPos({dock.RectClipped.Max.x - 20.0F, dock.RectClipped.GetCenter().y});
                ui.MouseClick(ImGuiMouseButton_Right);
                ui.ItemClick("//**/###content_browser_action_create_folder");
                ui.Yield();
                ui.ItemInputValue("//**/##ContentBrowserCreateFolderInput", "CoverageFolder");
                ui.ItemClick("//**/Create Folder");
                ui.Yield();

                OpenAssetCardAction(ui, "//**/###content_browser_action_asset_info");
                ui.KeyPress(ImGuiKey_Escape);
                ui.Yield();

                OpenAssetCardAction(ui, "//**/###content_browser_action_rename");
                ui.ItemInputValue("//**/##ContentBrowserRenameInput", "RenamedCoverageFolder");
                ui.ItemClick("//**/Cancel");
                ui.Yield();

                OpenAssetCardAction(ui, "//**/###content_browser_action_delete");
                ui.ItemClick("//**/Cancel");
            });
        }

        /** @brief Locates a settings navigation item by the identity used in the modal. */
        [[nodiscard]] std::string SettingsTabPath(const Editor::SettingsModalInternal::SettingsTab tab) {
            return "//**/$$" + std::to_string(static_cast<int>(tab)) + "/nav";
        }

        /** @brief Selects the typed destination independently of duplicate or translated labels. */
        void SelectSettingsTab(ImGuiTestContext &ui, const Editor::SettingsModalInternal::SettingsTab tab) {
            ui.ItemClick(SettingsTabPath(tab).c_str());
            ui.Yield();
        }

        /** @brief Scrolls the leading settings child so clipped tool destinations can be clicked. */
        void RevealSettingsTools(ImGuiTestContext &ui) {
            const auto general = ui.ItemInfo(SettingsTabPath(Editor::SettingsModalInternal::SettingsTab::General).c_str());
            IM_CHECK(general.Window != nullptr);
            ui.ScrollToBottom(general.Window->ID);
            ui.Yield();
        }

        /** @brief The unnamed scalar shares its ID with the scope containing both step buttons. */
        void InputNumericSetting(ImGuiTestContext &ui, const char *incrementPath, const char *value) {
            const auto increment = ui.ItemInfo(incrementPath);
            IM_CHECK(increment.ParentID != 0);
            ui.ItemInputValue(increment.ParentID, value);
        }

        void ExerciseSettingsNetworkAndPackages(ImGuiTestContext &ui) {
            SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Network);
            ui.Yield();
            InputNumericSetting(ui, "//**/##max-clients/+", "6");
            SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Packages);
            ui.Yield();
            InputNumericSetting(ui, "//**/##download-threads/+", "3");
        }

        void AddSettingsStep(UiScenarioPipe &pipeline, FullEditorUiTestHost &editor) {
            pipeline.Step("Exercise editor settings sections", [&editor](ImGuiTestContext &ui) {
                editor.Screens().DispatchMenuInvocation(
                    Editor::EditorMenuInvocation{Editor::EditorMenuAction::OpenEditorSettings, std::nullopt});
                ui.Yield();
                IM_CHECK(ui.ItemExists("//**/###settings_apply"));
                ui.ItemClick("//**/Combo#####startup");
                ui.ItemClick("//**/###combo_option_1");
                ui.ItemClick("//**/confirm-exit/toggle");
                ui.ItemClick("//**/restore-workspace/toggle");
                ui.ItemInputValue("//**/##default-scene", "assets/scenes/coverage.horo");
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Appearance);
                ui.Yield();
                ui.ItemInputValue("//**/##custom-theme", "coverage-theme.json");
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::CodeEditorAppearance);
                ui.ItemInputValue("//**/##font-size", "15");
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Input);
                ui.Yield();
                ui.ItemClick("//**/invert-y/toggle");
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Rendering);
                ui.Yield();
                ui.ItemClick("//**/Combo#####viewport");
                ui.ItemClick("//**/###combo_option_2");
                ui.ItemClick("//**/grid/toggle");
                ui.ItemClick("//**/Combo#####tier");
                ui.ItemClick("//**/###combo_option_2");
                ui.ItemInputValue("//**/##texture-budget", "768 MB");
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Audio);
                ui.Yield();
                ui.ItemClick("//**/Combo#####audio-device");
                ui.ItemClick("//**/###combo_option_1");
                ui.ItemClick("//**/audio-enabled/toggle");
                RevealSettingsTools(ui);
                ExerciseSettingsNetworkAndPackages(ui);
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Diagnostics);
                ui.Yield();
                ui.ItemClick("//**/Combo#####log-level");
                ui.ItemClick("//**/###combo_option_2");
                ui.ItemClick("//**/write-log/toggle");
                ui.ItemClick("//**/capture-stutter/toggle");
                InputNumericSetting(ui, "//**/##stutter/+", "24.5");
                SelectSettingsTab(ui, Editor::SettingsModalInternal::SettingsTab::Plugins);
                ui.Yield();
                ui.ItemClick("//**/Restore Defaults");
                ui.ItemClick("//**/###settings_apply");
                ui.ItemClick("//**/###settings_cancel");
            });
        }
    }  // namespace

    void ExerciseWorkspacePanels(UiScenarioPipe &pipeline, FullEditorUiTestHost &editor) {
        AddGlobalDockSteps(pipeline);
        AddContentBrowserStep(pipeline);
        AddMenuRoutingStep(pipeline, editor);
        AddSettingsStep(pipeline, editor);
    }

    void ExerciseAssetImport(UiScenarioPipe &pipeline, FullEditorUiTestHost &editor) {
        pipeline.Step("Import a mesh through the asset-import modal", [&editor](ImGuiTestContext &ui) {
            const std::filesystem::path source = editor.Screens().CurrentProjectRoot() / "Assets" / "coverage_triangle.obj";
            std::ofstream fixture{source, std::ios::binary};
            fixture << "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
            fixture.close();
            IM_CHECK(std::filesystem::is_regular_file(source));

            ui.Yield();
            editor.Screens().DispatchMenuInvocation(Editor::EditorMenuInvocation{Editor::EditorMenuAction::ImportAssets, std::nullopt});
            ui.Yield();
            IM_CHECK(editor.BeginAssetImport(source));
            ui.Yield();
            for (int frame = 0; frame < 30 && !ui.ItemExists("//**/##ImportFile0"); ++frame)
                ui.Yield();
            IM_CHECK(ui.ItemExists("//**/##ImportFile0"));
            ui.ItemClick("//**/##ImportFile0");
            auto *const modal =
                dynamic_cast<Editor::AssetImportModal *>(editor.Screens().Services().Get<Editor::EditorModalHost>().TopModal());
            IM_CHECK(modal != nullptr);
            const std::string advanced = "//**/" + std::string{modal->Localized("asset_import.advanced", "Advanced")};
            ui.ItemOpen(advanced.c_str());
            ui.Yield();
            const std::string createPreset =
                "//**/" + std::string{modal->Localized("asset_import.create_preset", "Create preset from current settings")};
            ui.MouseMove(advanced.c_str());
            for (int frame = 0; frame < 10 && !ui.ItemExists(createPreset.c_str()); ++frame) {
                ui.MouseWheelY(-2.0F);
                ui.Yield(3);
            }
            if (!ui.ItemExists(createPreset.c_str())) {
                IM_CHECK(ui.ItemExists(createPreset.c_str()));
                return;
            }
            ui.ItemClick(createPreset.c_str());
            ui.Yield();
            IM_CHECK(ui.ItemExists("//**/##PresetName"));
            ui.ItemInputValue("//**/##PresetName", "Coverage preset");
            const std::string create = "//**/" + std::string{modal->Localized("asset_import.create", "Create")};
            ui.ItemClick(create.c_str());
            ui.Yield();
            IM_CHECK(modal->ActivePresetName(0) == "Coverage preset");
            IM_CHECK(editor.ImportFirstPendingAsset());
            ui.Yield();
            IM_CHECK(ui.ItemExists("//**/Done"));
            ui.ItemClick("//**/Done");
            ui.Yield();

            editor.Screens().DispatchMenuInvocation(Editor::EditorMenuInvocation{Editor::EditorMenuAction::ImportAssets, std::nullopt});
            ui.Yield();
            IM_CHECK(editor.BeginAssetImport(source));
            IM_CHECK(editor.ImportFirstPendingAsset());
            IM_CHECK(editor.ResolvePendingAssetConflict());
            ui.Yield();
            IM_CHECK(ui.ItemExists("//**/Done"));
            ui.ItemClick("//**/Done");
        });
    }
}  // namespace Horo::Tests::FullEditorActions
