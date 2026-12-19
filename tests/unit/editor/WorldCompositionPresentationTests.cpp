#include "Horo/Editor/EditorDataBus.h"
#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorSettingsService.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "Horo/Foundation/DataBus.h"
#include "editor/screens/workspace/panels/world_composition/WorldCompositionView.h"
#include "editor/screens/workspace/world/WorldLayerOutliner.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <catch2/catch_test_macros.hpp>
#include <filesystem>
#include <imgui_internal.h>
#include <memory>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor::Tests {
    namespace {
        /** @brief Drives the standalone view using its real ImGui controls and catalog. */
        struct CompositionGui final {
            HeadlessEditorGuiFixture gui{{900, 1100}};
            EngineDataBus engineEvents;
            EditorDataBus editorEvents;
            LocalizationService localization{LocaleTag{"en-US"}};
            const ThemeContext theme{gui.Fonts()};
            const EditorSettingsSnapshot settings;
            const EditorGuiContext context{engineEvents, editorEvents, localization, theme, settings};
            WorldCompositionView view;

            CompositionGui() {
                ImGui::GetIO().IniFilename = nullptr;
                REQUIRE(
                    localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/en-US.json"));
                REQUIRE(localization.Prepare(LocaleTag{"en-US"}));
                REQUIRE(localization.ActivatePrepared());
            }

            WorldCompositionRequest Draw(const WorldCompositionFrame &frame, const bool blocked = false) {
                gui.BeginFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({860, 1060});
                ImGui::Begin("World Composition view", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
                auto result = view.Draw(frame, blocked, context);
                ImGui::End();
                gui.EndFrame();
                return result;
            }

            void Activate(const char *label) const {
                auto *window = ImGui::FindWindowByName("World Composition view");
                REQUIRE(window);
                ImGui::FocusWindow(window);
                ImGui::ActivateItemByID(window->GetID(label));
            }

            WorldCompositionRequest Press(const WorldCompositionFrame &frame, const std::string_view key, const bool blocked = false) {
                const auto label = "###" + std::string{key};
                Activate(label.c_str());
                return Draw(frame, blocked);
            }

            WorldCompositionRequest Type(const WorldCompositionFrame &frame, const char *label, const char *value) {
                Activate(label);
                static_cast<void>(Draw(frame));
                ImGui::GetIO().AddInputCharactersUTF8(value);
                return Draw(frame);
            }
        };

        /** @brief Distinguishes the workspace, source generation, and publication in the displayed fence. */
        WorldLayerOutlinerFrame Publication(const WorldLayerOutlinerFilter &filter) {
            return {
                .fence = {.owner = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000009").Value(),
                          .generation = WorldDocumentGeneration::Create(2).Value(),
                          .revision = WorldDocumentRevision::Create(3).Value()},
                .layers = std::make_shared<const std::vector<WorldStreaming::WorldLayerDescriptor>>(),
                .layerFilter = filter,
                .layerUndoCount = 1,
            };
        }

        /** @brief Checks the emitted action type before returning its exact evidence. */
        template <typename T> T RequireRequest(WorldCompositionRequest request) {
            REQUIRE(std::holds_alternative<T>(request));
            return std::get<T>(std::move(request));
        }
    }  // namespace

    TEST_CASE("World source activation keeps keyboard focus through a locale switch and respects pending commands",
              "[unit][editor][world_browser][keyboard]") {
        CompositionGui gui;
        auto &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json"));
        const WorldBrowserQuery query;
        const WorldCompositionFrame frame{.browserQuery = query};
        gui.Draw(frame);
        REQUIRE(std::holds_alternative<std::monostate>(gui.Type(frame, "##world_source", "World source.horoworld")));
        SECTION("A pending workspace command cannot be replaced") {
            CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "world.open_source", true)));
            CHECK(RequireRequest<WorldCompositionOpenSource>(gui.Press(frame, "world.open_source")).path == "World source.horoworld");
        }
        SECTION("Tab and Space activate the same source after switching languages") {
            io.AddKeyEvent(ImGuiKey_Tab, true);
            gui.Draw(frame);
            io.AddKeyEvent(ImGuiKey_Tab, false);
            gui.Draw(frame);
            const auto *context = ImGui::GetCurrentContext();
            REQUIRE(context->NavIdIsAlive);
            const auto focused = context->NavId;
            REQUIRE(gui.localization.Prepare(LocaleTag{"tr-TR"}));
            REQUIRE(gui.localization.ActivatePrepared());
            CHECK(std::holds_alternative<std::monostate>(gui.Draw(frame)));
            CHECK(context->NavId == focused);
            CHECK(context->NavIdIsAlive);
            io.AddKeyEvent(ImGuiKey_Space, true);
            const auto opened = RequireRequest<WorldCompositionOpenSource>(gui.Draw(frame));
            CHECK(opened.path == "World source.horoworld");
            io.AddKeyEvent(ImGuiKey_Space, false);
            CHECK(std::holds_alternative<std::monostate>(gui.Draw(frame)));
        }
    }

    TEST_CASE("World layer movement retains keyboard focus and the unfiltered ordinal across locales",
              "[unit][editor][world_browser][keyboard]") {
        CompositionGui gui;
        auto &io = ImGui::GetIO();
        io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
        REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor/tr-TR.json"));
        const WorldLayerOutlinerFilter filter{.name = "Gameplay"};
        auto source = Publication(filter);
        const auto layer = WorldStreaming::StreamingLayerId::Create(17).Value();
        source.layers = std::make_shared<const std::vector<WorldStreaming::WorldLayerDescriptor>>(
            std::vector<WorldStreaming::WorldLayerDescriptor>{{.id = WorldStreaming::StreamingLayerId::Create(0).Value(), .name = "Base"},
                                                              {.id = layer, .name = "Gameplay"},
                                                              {.id = WorldStreaming::StreamingLayerId::Create(21).Value(),
                                                               .name = "Props"}});
        const WorldBrowserQuery query;
        const WorldCompositionFrame frame{.document = &source, .browserQuery = query};
        gui.Draw(frame);
        gui.Draw(frame);
        auto *window = ImGui::FindWindowByName("World Composition view");
        REQUIRE(window);
        const auto row = window->GetID(static_cast<int>(layer.Value()));
        const auto move = ImHashStr("###workspace.world_layers.move_down", 0, row);
        ImGui::FocusWindow(window);
        ImGui::SetFocusID(move, window);
        ImGui::SetNavCursorVisible(true);
        gui.Draw(frame);
        const auto *context = ImGui::GetCurrentContext();
        REQUIRE(context->NavId == move);
        REQUIRE(context->NavIdIsAlive);
        REQUIRE(gui.localization.Prepare(LocaleTag{"tr-TR"}));
        REQUIRE(gui.localization.ActivatePrepared());
        CHECK(std::holds_alternative<std::monostate>(gui.Draw(frame)));
        CHECK(context->NavId == move);
        CHECK(context->NavIdIsAlive);
        io.AddKeyEvent(ImGuiKey_Space, true);
        const auto intent = RequireRequest<WorldLayerIntent>(gui.Draw(frame));
        CHECK(intent.action == WorldLayerAction::Execute);
        CHECK(intent.expected == source.fence);
        REQUIRE(intent.command);
        const auto *reorder = std::get_if<ReorderWorldLayer>(&*intent.command);
        REQUIRE(reorder);
        CHECK(reorder->layer == layer);
        CHECK(reorder->position == 2);
        io.AddKeyEvent(ImGuiKey_Space, false);
        CHECK(std::holds_alternative<std::monostate>(gui.Draw(frame)));
    }

    TEST_CASE("World Composition captures source, filter, and preview requests from the displayed publication",
              "[unit][editor][world_browser]") {
        CompositionGui gui;
        WorldBrowserQuery query;
        WorldCompositionFrame frame{.browserQuery = query};
        REQUIRE(std::holds_alternative<std::monostate>(gui.Draw(frame)));
        REQUIRE(std::holds_alternative<std::monostate>(gui.Type(frame, "##world_source", "World source.horoworld")));
        const auto opened = RequireRequest<WorldCompositionOpenSource>(gui.Press(frame, "world.open_source"));
        CHECK(opened.path == "World source.horoworld");
        CHECK_FALSE(opened.expected);

        const WorldLayerOutlinerFilter filter;
        const auto source = Publication(filter);
        frame.document = &source;
        const auto replaced = RequireRequest<WorldCompositionOpenSource>(gui.Press(frame, "world.open_source"));
        CHECK(replaced.path == opened.path);
        CHECK(replaced.expected == source.fence);

        const auto browsed = RequireRequest<WorldCompositionBrowse>(gui.Type(frame, "##world_search", "Guard"));
        CHECK(browsed.query.search == "Guard");
        CHECK(browsed.expected == source.fence);
        query = browsed.query;

        REQUIRE(std::holds_alternative<std::monostate>(gui.Type(frame, "##streaming_index", "Cooked world.index")));
        const auto mounted = RequireRequest<WorldCompositionMountPreview>(gui.Press(frame, "streaming.mount"));
        CHECK(mounted.path == "Cooked world.index");
        CHECK(mounted.expected == source.fence);
        CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "streaming.unmount", true)));
        CHECK(RequireRequest<WorldCompositionUnmountPreview>(gui.Press(frame, "streaming.unmount")).expected == source.fence);
        CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "world.close_source", true)));
        CHECK(RequireRequest<WorldCompositionCloseSource>(gui.Press(frame, "world.close_source")).expected == source.fence);
    }

    TEST_CASE("World Composition preserves bake and layer fences and releases its cached publication on detach",
              "[unit][editor][world_browser]") {
        CompositionGui gui;
        const WorldLayerOutlinerFilter filter;
        auto source = Publication(filter);
        const auto expected = source.fence;
        const WorldBrowserQuery query;
        WorldCompositionFrame frame{.document = &source, .browserQuery = query, .bakeAvailable = true};
        REQUIRE(std::holds_alternative<std::monostate>(gui.Draw(frame)));
        CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "world.bake", true)));
        const auto bake = RequireRequest<WorldCompositionBake>(gui.Press(frame, "world.bake"));
        CHECK(bake.mode == WorldCompositionBake::Mode::Bake);
        CHECK(bake.expected == expected);
        const auto validate = RequireRequest<WorldCompositionBake>(gui.Press(frame, "world.validate"));
        CHECK(validate.mode == WorldCompositionBake::Mode::Validate);
        CHECK(validate.expected == expected);

        frame.bakeOperation = OperationId{47};
        CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "world.bake")));
        CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "world.cancel_bake", true)));
        const auto cancel = RequireRequest<WorldCompositionCancelBake>(gui.Press(frame, "world.cancel_bake"));
        CHECK(cancel.operation == *frame.bakeOperation);
        CHECK(cancel.expected == expected);

        CHECK(std::holds_alternative<std::monostate>(gui.Press(frame, "workspace.world_layers.create", true)));
        const auto create = RequireRequest<WorldLayerIntent>(gui.Press(frame, "workspace.world_layers.create"));
        CHECK(create.action == WorldLayerAction::Create);
        CHECK(create.expected == expected);
        const auto undo = RequireRequest<WorldLayerIntent>(gui.Press(frame, "workspace.world_layers.undo"));
        CHECK(undo.action == WorldLayerAction::Undo);
        CHECK(undo.expected == expected);
        CHECK(source.layerUndoCount == 1);

        const std::weak_ptr retained{source.layers};
        frame.document = nullptr;
        source.layers.reset();
        CHECK_FALSE(retained.expired());
        gui.view.Detach();
        CHECK(retained.expired());
    }
}  // namespace Horo::Editor::Tests
