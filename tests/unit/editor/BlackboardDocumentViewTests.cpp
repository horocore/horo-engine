#include "Horo/Editor/DocumentRecoveryRecord.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardDocumentView.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

namespace Horo::Editor {
    namespace {
        constexpr GuiLocalizationScope BlackboardText{"workspace.blackboard"};
        constexpr const char *Window = "Blackboard document test";

        /** @brief Keeps localized controls distinct and records the captions drawn by the production view. */
        class BlackboardLabels final : public ILocalizationService {
        public:
            const std::string &Get(std::string_view, std::string_view key) const override {
                return labels_.try_emplace(std::string{key}, "Localized " + std::string{key}).first->second;
            }

            bool Used(std::string_view key) const {
                return labels_.contains(key);
            }

        private:
            mutable std::map<std::string, std::string, std::less<>> labels_;
        };

        /** @brief Hosts the real drawing path with the same borrowed document and widget services as the workspace adapter. */
        struct BlackboardDocumentRenderFixture final {
            Tests::HeadlessEditorGuiFixture imgui{{1024.0F, 1080.0F}};
            BlackboardLabels labels;
            BlackboardWorkspaceDocument document;
            BlackboardDocumentDraft draft;
            const AI::BlackboardKeyId first = AI::BlackboardKeyId::Create(3).Value();
            const AI::BlackboardKeyId second = AI::BlackboardKeyId::Create(7).Value();

            BlackboardDocumentRenderFixture() {
                auto &io = ImGui::GetIO();
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
                Theme::ApplyCurrentTheme();

                const auto schemaId = AI::BlackboardSchemaId::Create(11).Value();
                const std::array keys{AI::BlackboardKeyDescriptor{.key = first}, AI::BlackboardKeyDescriptor{.key = second}};
                auto captured = AI::BlackboardSchema::Capture({.identity = schemaId, .keys = keys});
                REQUIRE(captured.HasValue());
                const auto schema = std::make_shared<const AI::BlackboardSchema>(std::move(captured).Value());
                document.snapshot = {
                    .document = {.instance = DocumentInstanceId::Create(39).Value()},
                    .revision = 4,
                    .source = std::make_shared<const BlackboardSchemaSource>(
                        BlackboardSchemaSource{.schema = schemaId, .rows = {{keys[0], "First"}, {keys[1], "Second"}}}),
                    .schema = schema,
                    .durableSchema = schema,
                    .nextKey = AI::BlackboardKeyId::Create(8).Value(),
                    .sourceDigest = Sha256Digest{},
                };
            }

            BlackboardDocumentViewOutput Draw(bool commandPending = false) {
                imgui.BeginFrame();
                ImGui::SetNextWindowPos({0.0F, 0.0F});
                ImGui::SetNextWindowSize({540.0F, 1000.0F});
                ImGui::Begin(Window, nullptr, ImGuiWindowFlags_NoSavedSettings);
                auto output =
                    DrawBlackboardDocumentView(draft, {.document = document, .commandPending = commandPending}, labels, imgui.Fonts());
                ImGui::End();
                imgui.EndFrame();
                REQUIRE(ImGui::GetDrawData()->TotalVtxCount > 0);
                return output;
            }

            void Activate(std::string_view action, bool keyAction = false) {
                ActivateControl(BlackboardText.Text(labels, action).c_str(), keyAction);
            }

            void ActivateControl(const char *id, bool keyControl) const {
                auto *window = ImGui::FindWindowByName(Window);
                REQUIRE(window);
                ImGui::FocusWindow(window);
                const auto scope = keyControl ? window->GetID(std::to_string(draft.selected.Value()).c_str()) : window->IDStack.back();
                ImGui::ActivateItemByID(ImHashStr(id, 0, scope));
            }
        };
    }  // namespace

    TEST_CASE("Blackboard view reserves an occupied command slot while reporting active text input", "[unit][editor][blackboard]") {
        BlackboardDocumentRenderFixture fixture;
        fixture.document.snapshot.dirty = true;
        const auto idle = fixture.Draw();
        CHECK_FALSE(idle.request);
        CHECK_FALSE(idle.textInputOwned);

        fixture.Activate("save");
        CHECK_FALSE(fixture.Draw(true).request);
        fixture.Activate("save");
        const auto save = fixture.Draw();
        REQUIRE(save.request);
        CHECK(save.request->operation == BlackboardDocumentOperation::Save);
        CHECK(save.request->fence.instance == fixture.document.snapshot.document.instance);
        CHECK(save.request->fence.revision == fixture.document.snapshot.revision);

        fixture.ActivateControl("BlackboardName", true);
        const auto typing = fixture.Draw(true);
        CHECK(typing.textInputOwned);
        CHECK_FALSE(typing.request);
    }

    TEST_CASE("Blackboard recovery actions retain the displayed record and staged edits hide key controls", "[unit][editor][blackboard]") {
        BlackboardDocumentRenderFixture fixture;
        fixture.document.recovery = std::make_shared<const DocumentRecoveryRecord>();
        SECTION("Restore and discard keep the exact inspected record") {
            CHECK_FALSE(fixture.Draw().request);
            fixture.Activate("restore_recovery");
            const auto restore = fixture.Draw();
            REQUIRE(restore.request);
            CHECK(restore.request->operation == BlackboardDocumentOperation::RestoreRecovery);
            CHECK(restore.request->recovery == fixture.document.recovery);
            CHECK(restore.request->fence.revision == fixture.document.snapshot.revision);

            fixture.document.snapshot.dirty = true;
            fixture.Activate("restore_recovery");
            CHECK_FALSE(fixture.Draw().request);
            fixture.Activate("discard_recovery");
            const auto discard = fixture.Draw();
            REQUIRE(discard.request);
            CHECK(discard.request->operation == BlackboardDocumentOperation::DiscardRecovery);
            CHECK(discard.request->recovery == fixture.document.recovery);
        }
        SECTION("Staged reference edits keep their save action and suppress key editing") {
            fixture.document.referenceEditStaged = true;
            fixture.document.snapshot.dirty = true;
            CHECK_FALSE(fixture.Draw().request);
            CHECK(fixture.labels.Used("workspace.blackboard.reference_save"));
            CHECK_FALSE(fixture.labels.Used("workspace.blackboard.keys"));

            fixture.Activate("reference_save");
            const auto save = fixture.Draw();
            REQUIRE(save.request);
            CHECK(save.request->operation == BlackboardDocumentOperation::Save);
        }
    }

    TEST_CASE("Blackboard diagnostic selection drives revision-fenced durable key review", "[unit][editor][blackboard]") {
        BlackboardDocumentRenderFixture fixture;
        fixture.document.usageReviewAvailable = true;
        fixture.document.diagnosticKey = fixture.second;
        fixture.document.diagnosticKeyRequest = 2;
        CHECK_FALSE(fixture.Draw().request);
        REQUIRE(fixture.draft.selected == fixture.second);
        CHECK(fixture.draft.name == "Second");

        fixture.Activate("usage_review", true);
        const auto review = fixture.Draw();
        REQUIRE(review.request);
        CHECK(review.request->operation == BlackboardDocumentOperation::ReviewUsages);
        CHECK(review.request->reviewKey == fixture.second);
        CHECK(review.request->fence.instance == fixture.document.snapshot.document.instance);
        CHECK(review.request->fence.revision == fixture.document.snapshot.revision);
        CHECK_FALSE(review.request->edit);

        fixture.document.reviewingUsages = true;
        fixture.Activate("usage_review", true);
        CHECK_FALSE(fixture.Draw().request);
        CHECK(fixture.labels.Used("workspace.blackboard.usage_pending"));

        fixture.document.reviewingUsages = false;
        fixture.draft.name = "Unsubmitted";
        ++fixture.document.snapshot.revision;
        CHECK_FALSE(fixture.Draw().request);
        CHECK(fixture.draft.selected == fixture.second);
        CHECK(fixture.draft.name == "Second");

        fixture.document.snapshot.document.instance = DocumentInstanceId::Create(40).Value();
        fixture.document.diagnosticKeyRequest = 0;
        CHECK_FALSE(fixture.Draw().request);
        CHECK(fixture.draft.selected == fixture.first);
    }
}  // namespace Horo::Editor
