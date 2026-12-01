#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "../runtime/save/SaveCatalogTestUtils.h"
#include "EditorPlayRuntimeBinding.h"
#include "editor/modals/save_load/SaveLoadManagerModalFactory.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <filesystem>
#include <imgui_internal.h>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Portable owner probe that publishes snapshots and records any direct workflow calls. */
        struct SaveSession final : EditorPlaySaveSession {
            std::shared_ptr<const PlaySaveSnapshot> publication;
            unsigned ownerCalls{};

            std::shared_ptr<const PlaySaveSnapshot> Snapshot() const noexcept override {
                return publication;
            }

            Result<void> Request(const PlaySaveCommand &) override {
                ++ownerCalls;
                return Result<void>::Success();
            }

            Result<void> CommitAtSafePoint(const Runtime::FrameContext &) override {
                ++ownerCalls;
                return Result<void>::Success();
            }

            void BeginRetirement() noexcept override {
                ++ownerCalls;
            }

            bool IsSettled() const noexcept override {
                return !publication || !publication->operationPending;
            }
        };

        /** @brief Builds the same immutable slot consent data the product host publishes. */
        std::shared_ptr<const Runtime::SaveManagerProjection> ProjectSlots(std::uint64_t revision, std::uint8_t generation) {
            const Runtime::SaveNamespaceBindingSnapshot binding{.active = Runtime::Test::CatalogNamespace(),
                                                                .state = Runtime::SaveNamespaceBindingState::Available,
                                                                .revision = 1};
            const Runtime::SaveSlotIndex catalog{.revision = revision, .entries = {Runtime::Test::Entry(1, generation)}};
            const Runtime::SaveManagerProfileSource profile{*binding.active, true};
            auto result = Runtime::SaveManagerProjection::Create({binding, catalog, revision, std::span{&profile, 1}});
            REQUIRE(result.HasValue());
            return std::make_shared<const Runtime::SaveManagerProjection>(std::move(result).Value());
        }

        /** @brief Opens the production factory in a modal host and activates real controls in a headless ImGui context. */
        struct SaveModalDriver final {
            Tests::EditorGuiContextFixture gui{{900.0F, 680.0F}};
            EditorModalHost host{gui.editorEvents, gui.input};

            explicit SaveModalDriver(const std::shared_ptr<EditorPlayRuntimeBinding> &binding) {
                REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_TEST_LOCALIZATION_DIR} / "en-US.json"));
                REQUIRE(host.OpenRoot(MakeSaveLoadManagerModal(gui.context, binding)).HasValue());
                Render();
                Render();
            }

            void Render() {
                host.OnUpdate(0.0F);
                gui.imgui.BeginFrame();
                host.Draw();
                gui.imgui.EndFrame();
            }

            void SelectFirstSlot() {
                auto &body = Child("##PlaySaveBody");
                const auto firstRow = body.GetID(0);
                const auto name = Runtime::Test::Entry(1, 1).display.displayName;
                ImGui::ActivateItemByID(ImHashStr(name.c_str(), name.size(), firstRow));
                Render();
            }

            void Press(std::string_view action, std::string_view window = "##PlaySaveBody") {
                const auto &label = gui.localization.Get("editor", std::string{"workspace.play_save."}.append(action));
                ImGui::ActivateItemByID(Child(window).GetID(label.c_str()));
                Render();
            }

        private:
            ImGuiWindow &Child(std::string_view marker) const {
                const auto found = std::ranges::find_if(GImGui->Windows, [marker](const ImGuiWindow *window) {
                    return window->ParentWindow && window->ParentWindow->ID == ImHashStr("PlaySaveManager") &&
                           std::string_view{window->Name}.find(marker) != std::string_view::npos;
                });
                REQUIRE(found != GImGui->Windows.end());
                return **found;
            }
        };
    }  // namespace

    TEST_CASE("Play Save Manager enqueues exact slot consent without invoking or retiring the owner", "[editor][save][modal]") {
        const auto command = GENERATE(PlaySaveCommandKind::Load, PlaySaveCommandKind::Delete);
        const auto action = command == PlaySaveCommandKind::Load ? "load" : "delete";
        const auto consentKind =
            command == PlaySaveCommandKind::Load ? Runtime::SaveManagerCommandKind::Load : Runtime::SaveManagerCommandKind::Delete;
        SaveSession save;
        auto binding = std::make_shared<EditorPlayRuntimeBinding>();
        binding->save = &save;
        const auto original = ProjectSlots(1, 1);
        save.publication = std::make_shared<const PlaySaveSnapshot>(
            PlaySaveSnapshot{.revision = 1, .availability = PlaySaveAvailability::Ready, .manager = original});
        SaveModalDriver modal{binding};

        modal.Press(action);
        CHECK_FALSE(binding->saveCommand);
        modal.SelectFirstSlot();
        modal.Press(action);
        REQUIRE(binding->saveCommand);
        REQUIRE(binding->saveCommand->selection);
        CHECK(binding->saveCommand->kind == command);
        CHECK(binding->saveCommand->selection->kind == consentKind);
        CHECK(original->ValidateCommand(*binding->saveCommand->selection).HasValue());
        const auto firstConsent = *binding->saveCommand->selection;

        modal.Press("refresh");
        REQUIRE(binding->saveCommand);
        CHECK(binding->saveCommand->kind == command);
        binding->saveCommand.reset();
        const auto latest = ProjectSlots(2, 2);
        save.publication = std::make_shared<const PlaySaveSnapshot>(
            PlaySaveSnapshot{.revision = 2, .availability = PlaySaveAvailability::Ready, .manager = latest});
        modal.Render();
        modal.Press(action);
        REQUIRE(binding->saveCommand);
        REQUIRE(binding->saveCommand->selection);
        CHECK(latest->ValidateCommand(firstConsent).HasError());
        CHECK(latest->ValidateCommand(*binding->saveCommand->selection).HasValue());

        modal.Press("close", "##ModalFooter");
        CHECK_FALSE(modal.host.HasOpenModal());
        CHECK(binding->saveCommand);
        CHECK(binding->save == &save);
        CHECK(save.ownerCalls == 0);
    }

    TEST_CASE("Play Save Manager withdraws queued intents and leaves cancellation of admitted work to Play", "[editor][save][modal]") {
        SaveSession save;
        auto binding = std::make_shared<EditorPlayRuntimeBinding>();
        binding->save = &save;
        save.publication = std::make_shared<const PlaySaveSnapshot>(PlaySaveSnapshot{.availability = PlaySaveAvailability::Ready});
        SaveModalDriver modal{binding};

        modal.Press("save");
        REQUIRE(binding->saveCommand);
        CHECK(binding->saveCommand->kind == PlaySaveCommandKind::SaveNew);
        CHECK_FALSE(binding->saveCommand->selection);
        modal.Press("cancel");
        CHECK_FALSE(binding->saveCommand);

        save.publication = std::make_shared<const PlaySaveSnapshot>(
            PlaySaveSnapshot{.revision = 1, .availability = PlaySaveAvailability::Ready, .operationPending = true});
        modal.Render();
        modal.Press("save");
        CHECK_FALSE(binding->saveCommand);
        modal.Press("cancel");
        REQUIRE(binding->saveCommand);
        CHECK(binding->saveCommand->kind == PlaySaveCommandKind::Cancel);
        modal.Press("cancel");
        REQUIRE(binding->saveCommand);
        CHECK(binding->saveCommand->kind == PlaySaveCommandKind::Cancel);

        binding->revoked = true;
        binding->saveCommand.reset();
        modal.Press("cancel");
        modal.Press("refresh");
        CHECK_FALSE(binding->saveCommand);
        CHECK(save.ownerCalls == 0);
    }
}  // namespace Horo::Editor
