#include "Horo/Editor/DocumentRecoveryRecord.h"
#include "Horo/Editor/Localization/LocalizedGui.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardDocumentView.h"
#include "editor/screens/workspace/ai/blackboard/BlackboardWorkspaceDocument.h"
#include "helpers/editor_ui/HeadlessImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <imgui_internal.h>
#include <limits>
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

            explicit BlackboardDocumentRenderFixture(AI::BlackboardValueKind firstKind = AI::BlackboardValueKind::Boolean)
                : BlackboardDocumentRenderFixture(AI::BlackboardKeyDescriptor{.kind = firstKind}) {}

            explicit BlackboardDocumentRenderFixture(AI::BlackboardKeyDescriptor descriptor) {
                auto &io = ImGui::GetIO();
                io.IniFilename = nullptr;
                io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
                Theme::ApplyCurrentTheme();

                const auto schemaId = AI::BlackboardSchemaId::Create(11).Value();
                descriptor.key = first;
                const std::array keys{std::move(descriptor), AI::BlackboardKeyDescriptor{.key = second}};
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

    TEST_CASE("Blackboard world coordinate defaults use the typed draft and durable review", "[unit][editor][blackboard]") {
        BlackboardDocumentRenderFixture fixture{AI::BlackboardValueKind::WorldCoordinate};
        fixture.document.usageReviewAvailable = true;
        REQUIRE_FALSE(fixture.Draw().request);
        fixture.ActivateControl("BlackboardCoordinateDefaultX", true);
        const auto input = fixture.Draw();
        CHECK(input.textInputOwned);
        CHECK_FALSE(input.request);
        ImGui::ClearActiveID();

        fixture.draft.coordinateDefault = {"-9223372036854775808", "9007199254740993", "9223372036854775807"};
        SECTION("a partial axis has no effect") {
            fixture.draft.coordinateDefault[1].clear();
            fixture.Activate("apply_default", true);
            CHECK_FALSE(fixture.Draw().request);
            CHECK_FALSE(fixture.draft.proposed.defaultValue);
            CHECK(fixture.labels.Used("workspace.blackboard.default_coordinate_invalid"));
        }
        SECTION("an out-of-range axis has no effect") {
            fixture.draft.coordinateDefault[2] = "9223372036854775808";
            fixture.Activate("apply_default", true);
            CHECK_FALSE(fixture.Draw().request);
            CHECK_FALSE(fixture.draft.proposed.defaultValue);
        }
        SECTION("the exact signed values are applied to the detached proposal and reviewed explicitly") {
            fixture.Activate("apply_default", true);
            CHECK_FALSE(fixture.Draw().request);
            const AI::BlackboardValue expected = AI::BlackboardScalarValue{
                Math::WorldCoordinate64::FromMillimeters(std::numeric_limits<std::int64_t>::min(), 9'007'199'254'740'993LL,
                                                         std::numeric_limits<std::int64_t>::max())};
            REQUIRE(fixture.draft.proposed.defaultValue == expected);
            CHECK_FALSE(fixture.document.snapshot.source->rows.front().descriptor.defaultValue);

            fixture.Activate("review_change", true);
            const auto review = fixture.Draw();
            REQUIRE(review.request);
            CHECK(review.request->operation == BlackboardDocumentOperation::ReviewUsages);
            CHECK(review.request->fence.instance == fixture.document.snapshot.document.instance);
            CHECK(review.request->fence.revision == fixture.document.snapshot.revision);
            REQUIRE(review.request->edit);
            const auto *changed = std::get_if<EditBlackboardKey>(&*review.request->edit);
            REQUIRE(changed);
            CHECK(changed->descriptor.key == fixture.first);
            CHECK(changed->descriptor.defaultValue == expected);

            fixture.Activate("clear_default", true);
            CHECK_FALSE(fixture.Draw().request);
            CHECK_FALSE(fixture.draft.proposed.defaultValue);
            CHECK(fixture.draft.coordinateDefault == std::array<std::string, 3>{});
        }
    }

    TEST_CASE("Blackboard collection changes stay in the selected key proposal until durable review", "[unit][editor][blackboard]") {
        AI::BlackboardCollectionValue saved{.elementKind = AI::BlackboardValueKind::SignedInteger, .count = 2};
        saved.elements[0] = std::int64_t{42};
        saved.elements[1] = std::int64_t{13};
        BlackboardDocumentRenderFixture fixture{AI::BlackboardKeyDescriptor{.kind = AI::BlackboardValueKind::SignedInteger,
                                                                            .cardinality = AI::BlackboardValueCardinality::Collection,
                                                                            .maximumCollectionElements = 2,
                                                                            .defaultValue = saved}};
        fixture.document.usageReviewAvailable = true;
        REQUIRE_FALSE(fixture.Draw().request);
        REQUIRE(fixture.draft.collectionDefaultItem == 1);
        CHECK(fixture.draft.numericDefault == "13");

        fixture.draft.numericDefault = "17";
        CHECK_FALSE(fixture.Draw().request);
        CHECK(fixture.draft.proposed.defaultValue == AI::BlackboardValue{saved});
        fixture.Activate("apply_default", true);
        CHECK_FALSE(fixture.Draw().request);
        auto expected = saved;
        expected.elements[1] = std::int64_t{17};
        REQUIRE(fixture.draft.proposed.defaultValue == AI::BlackboardValue{expected});
        CHECK(fixture.document.snapshot.source->rows.front().descriptor.defaultValue == AI::BlackboardValue{saved});

        fixture.Activate("review_change", true);
        const auto output = fixture.Draw();
        REQUIRE(output.request);
        CHECK(output.request->operation == BlackboardDocumentOperation::ReviewUsages);
        CHECK(output.request->fence.instance == fixture.document.snapshot.document.instance);
        CHECK(output.request->fence.revision == fixture.document.snapshot.revision);
        REQUIRE(output.request->edit);
        const auto *change = std::get_if<EditBlackboardKey>(&*output.request->edit);
        REQUIRE(change);
        CHECK(change->descriptor.key == fixture.first);
        CHECK(change->descriptor.defaultValue == AI::BlackboardValue{expected});

        ++fixture.document.snapshot.revision;
        REQUIRE_FALSE(fixture.Draw().request);
        CHECK(fixture.draft.numericDefault == "13");
        CHECK(fixture.draft.proposed.defaultValue == AI::BlackboardValue{saved});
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
