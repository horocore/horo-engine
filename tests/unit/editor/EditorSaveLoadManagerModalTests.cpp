#include "../../helpers/editor_ui/HeadlessEditorGuiFixture.h"
#include "../runtime/save/SaveCatalogTestUtils.h"
#include "EditorPlayRuntimeBinding.h"
#include "editor/modals/save_load/SaveLoadManagerModalFactory.h"

#include <algorithm>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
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
        std::shared_ptr<const Runtime::SaveManagerProjection> ProjectSlots(std::uint64_t revision, std::uint8_t generation,
                                                                           std::string name = "Slot") {
            const Runtime::SaveNamespaceBindingSnapshot binding{.active = Runtime::Test::CatalogNamespace(),
                                                                .state = Runtime::SaveNamespaceBindingState::Available,
                                                                .revision = 1};
            Runtime::SaveSlotIndex catalog{.revision = revision, .entries = {Runtime::Test::Entry(1, generation)}};
            catalog.entries[0].display.displayName = std::move(name);
            const Runtime::SaveManagerProfileSource profile{*binding.active, true};
            auto result = Runtime::SaveManagerProjection::Create({binding, catalog, revision, std::span{&profile, 1}});
            REQUIRE(result.HasValue());
            return std::make_shared<const Runtime::SaveManagerProjection>(std::move(result).Value());
        }

        /** @brief Opens the production factory in a modal host and activates real controls in a headless ImGui context. */
        struct SaveModalDriver final {
            Tests::EditorGuiContextFixture gui;
            EditorModalHost host{gui.editorEvents, gui.input};

            explicit SaveModalDriver(const std::shared_ptr<EditorPlayRuntimeBinding> &binding, const std::string &locale = "en-US",
                                     ImVec2 display = {900, 680})
                : gui(display) {
                ImGui::GetIO().IniFilename = nullptr;
                ImGui::GetIO().ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard | ImGuiConfigFlags_NavEnableGamepad;
                ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_HasGamepad;
                REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_TEST_LOCALIZATION_DIR} / "en-US.json"));
                if (locale != "en-US")
                    REQUIRE(gui.localization.LoadCatalogFile(std::filesystem::path{HORO_TEST_LOCALIZATION_DIR} / (locale + ".json")));
                REQUIRE(gui.localization.Prepare({locale}));
                REQUIRE(gui.localization.ActivatePrepared());
                REQUIRE(host.OpenRoot(MakeSaveLoadManagerModal(gui.context, binding)).HasValue());
                Render();
                Render();
            }

            void Render(std::string *text = nullptr) {
                host.OnUpdate(0.0F);
                gui.imgui.BeginFrame();
                if (text)
                    ImGui::LogToBuffer();
                host.Draw();
                if (text) {
                    *text = GImGui->LogBuffer.c_str();
                    ImGui::LogFinish();
                }
                gui.imgui.EndFrame();
            }

            void SelectFirstSlot(std::uint8_t generation = 1) {
                const auto row = Runtime::Test::Entry(1, generation).publication;
                const auto slot = static_cast<int>(Runtime::PersistentSaveIdentityHash<Runtime::SaveGameSlotIdentityTag>{}(row.slot));
                const auto version =
                    static_cast<int>(Runtime::PersistentSaveIdentityHash<Runtime::SlotGenerationIdentityTag>{}(row.generation));
                const auto scope = ImHashData(&version, sizeof(version), Child("##PlaySaveBody").GetID(slot));
                ImGui::ActivateItemByID(ImHashStr("##slot", 0, scope));
                Render();
            }

            ImGuiID Control(std::string_view action, std::string_view window, const char *root) const {
                const auto &label = gui.localization.Get("editor", std::string{"workspace.play_save."}.append(action));
                REQUIRE_FALSE(label.starts_with("[missing:"));
                return Child(window, root).GetID(label.c_str());
            }

            void Press(std::string_view action, std::string_view window = "##PlaySaveBody", const char *root = "PlaySaveManager") {
                ImGui::ActivateItemByID(Control(action, window, root));
                Render();
            }

            void OpenConfirmation(std::uint8_t generation = 1) {
                SelectFirstSlot(generation);
                const auto parent = host.TopModalId();
                Press("delete");
                Render();
                Render();
                REQUIRE(host.TopModalId() != parent);
            }

            ImGuiWindow &Child(std::string_view marker, const char *root = "PlaySaveManager") const {
                const auto found = std::ranges::find_if(GImGui->Windows, [marker, root](const ImGuiWindow *window) {
                    return window->ParentWindow && window->ParentWindow->ID == ImHashStr(root) &&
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
        const auto admit = [&](std::uint8_t generation) {
            if (command == PlaySaveCommandKind::Delete) {
                modal.OpenConfirmation(generation);
                REQUIRE_FALSE(binding->saveCommand);
                modal.Press("confirm_delete", "##DeleteBody", "PlayDeleteConfirmation");
            } else {
                modal.SelectFirstSlot(generation);
                modal.Press(action);
            }
        };
        admit(1);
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
        REQUIRE_FALSE(binding->saveCommand);
        admit(2);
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

    TEST_CASE("Play Save Manager wraps literal slot names and preserves keyboard selection on narrow surfaces",
              "[editor][save][modal][localization]") {
        SaveSession save;
        auto binding = std::make_shared<EditorPlayRuntimeBinding>();
        binding->save = &save;
        const auto name = std::string{"##Dünya 100% "} + std::string(96, 'x') + "###son";
        const auto manager = ProjectSlots(1, 1, name);
        save.publication = std::make_shared<const PlaySaveSnapshot>(
            PlaySaveSnapshot{.revision = 1, .availability = PlaySaveAvailability::Ready, .manager = manager});
        SaveModalDriver modal{binding, "tr-TR", {400, 620}};
        std::string text;
        modal.Render(&text);
        CHECK(text.find(name) != std::string::npos);
        CHECK(modal.Child("##PlaySaveBody").ScrollMax.x == 0);
        modal.SelectFirstSlot();
        modal.Press("load");
        REQUIRE(binding->saveCommand);
        REQUIRE(binding->saveCommand->selection);
        CHECK(binding->saveCommand->kind == PlaySaveCommandKind::Load);
        CHECK(manager->ValidateCommand(*binding->saveCommand->selection).HasValue());
    }

    TEST_CASE("Play Save Manager never retargets a pending delete to another publication", "[editor][save][modal]") {
        SaveSession save;
        auto binding = std::make_shared<EditorPlayRuntimeBinding>();
        binding->save = &save;
        save.publication = std::make_shared<const PlaySaveSnapshot>(
            PlaySaveSnapshot{.revision = 1, .availability = PlaySaveAvailability::Ready, .manager = ProjectSlots(1, 1)});
        SaveModalDriver modal{binding};
        modal.OpenConfirmation();
        REQUIRE_FALSE(binding->saveCommand);
        SECTION("slot replaced") {
            save.publication = std::make_shared<const PlaySaveSnapshot>(
                PlaySaveSnapshot{.revision = 2, .availability = PlaySaveAvailability::Ready, .manager = ProjectSlots(2, 2)});
        }
        SECTION("binding revoked") {
            binding->revoked = true;
        }
        SECTION("publication withdrawn") {
            save.publication.reset();
        }
        SECTION("another operation started") {
            save.publication = std::make_shared<const PlaySaveSnapshot>(PlaySaveSnapshot{.revision = 2,
                                                                                         .availability = PlaySaveAvailability::Ready,
                                                                                         .manager = ProjectSlots(1, 1),
                                                                                         .operationPending = true});
        }
        modal.Press("confirm_delete", "##DeleteBody", "PlayDeleteConfirmation");
        CHECK_FALSE(binding->saveCommand);
        modal.Press("keep", "##ModalFooter", "PlayDeleteConfirmation");
        CHECK(modal.host.HasOpenModal());
        CHECK_FALSE(binding->saveCommand);
        CHECK(save.ownerCalls == 0);
    }

    TEST_CASE("Play Save Manager focuses the safe localized choice on a narrow scaled surface", "[editor][save][modal][localization]") {
        const auto locale = GENERATE(std::string{"en-US"}, std::string{"tr-TR"});
        SaveSession save;
        auto binding = std::make_shared<EditorPlayRuntimeBinding>();
        binding->save = &save;
        const auto longName = std::string{"Dünya 100% "} + std::string(200, 'x');
        save.publication = std::make_shared<const PlaySaveSnapshot>(
            PlaySaveSnapshot{.revision = 1, .availability = PlaySaveAvailability::Ready, .manager = ProjectSlots(1, 1, longName)});
        SaveModalDriver modal{binding, locale, {400, 620}};

        struct RestoreScale final {
            int previous{static_cast<int>(std::lround(Theme::GetActiveTokens().sizes.uiScale * 100))};

            ~RestoreScale() {
                Theme::SetUiScalePercent(previous);
            }
        } restore;

        Theme::SetUiScalePercent(150);
        modal.Render();
        const auto parent = modal.host.TopModalId();
        modal.OpenConfirmation();
        modal.Render();
        CHECK(GImGui->NavId == modal.Control("keep", "##ModalFooter", "PlayDeleteConfirmation"));
        const auto &body = modal.Child("##DeleteBody", "PlayDeleteConfirmation");
        const auto &footer = modal.Child("##ModalFooter", "PlayDeleteConfirmation");
        CHECK(body.Size.y > 0);
        CHECK(body.ScrollMax.x == 0);
        CHECK(footer.ScrollMax.x == 0);
        CHECK(footer.Pos.y + footer.Size.y <= ImGui::GetIO().DisplaySize.y);
        const auto key = GENERATE(ImGuiKey_Enter, ImGuiKey_Space, ImGuiKey_GamepadFaceDown, ImGuiKey_Escape);
        CAPTURE(locale, key);
        ImGui::GetIO().AddKeyEvent(key, true);
        modal.Render();
        ImGui::GetIO().AddKeyEvent(key, false);
        modal.Render();
        CHECK_FALSE(binding->saveCommand);
        CHECK(modal.host.TopModalId() == parent);
        CHECK(save.ownerCalls == 0);
    }

    TEST_CASE("Play Save Manager destructive copy is translated without fallback", "[editor][save][modal][localization]") {
        const auto locale = GENERATE(std::string{"en-US"}, std::string{"tr-TR"});
        LocalizationService service{LocaleTag{locale}};
        REQUIRE(service.LoadCatalogFile(std::filesystem::path{HORO_TEST_LOCALIZATION_DIR} / (locale + ".json")));
        REQUIRE(service.Prepare({locale}));
        REQUIRE(service.ActivatePrepared());
        for (const auto key : {"delete_title", "delete_warning", "delete_stale", "confirm_delete", "keep"}) {
            const auto &text = service.Get("editor", std::string{"workspace.play_save."}.append(key));
            CHECK_FALSE(text.empty());
            CHECK_FALSE(text.starts_with("[missing:"));
        }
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
