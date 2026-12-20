#include "Horo/Editor/PCGPreviewOverlay.h"
#include "PCGCanvasTestSupport.h"
#include "editor/screens/workspace/EditorWorkspaceViewModel.h"

#include <thread>
#include <utility>

namespace Horo::Editor {
    using namespace PCGCanvasTestSupport;

    namespace {
        /** @brief Refreshes through the production workspace route and waits only in the bounded test harness. */
        std::shared_ptr<const PCGPreviewOverlay> RefreshPreview(CanvasWorkspace &fixture) {
            fixture.Send(fixture.Request(PCGEditorAction::PreviewRefresh));
            REQUIRE_FALSE(fixture.View().error);
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (fixture.View().preview.phase == PCGPreviewPhase::Evaluating && std::chrono::steady_clock::now() < deadline) {
                fixture.controller->UpdatePCGPreviews();
                std::this_thread::yield();
            }
            REQUIRE(fixture.View().preview.phase == PCGPreviewPhase::Ready);
            REQUIRE(fixture.View().preview.overlay);
            CHECK(fixture.View().preview.overlay->fence.documentRevision == fixture.View().snapshot.revision);
            return fixture.View().preview.overlay;
        }
    }  // namespace

    TEST_CASE("Registered PCG preview evaluates real unsaved source and revokes overlays through canonical commands",
              "[unit][editor][pcg][preview][workspace]") {
        CanvasWorkspace fixture{true};
        REQUIRE(fixture.View().previewAvailable);
        const auto before = fixture.View().snapshot;
        const auto overlay = RefreshPreview(fixture);
        const auto detached = fixture.controller->ViewModel();
        REQUIRE(overlay->candidate.Outputs().size() == 1);
        CHECK(overlay->candidate.Outputs().front().points->PointCount() == 256);
        fixture.Unchanged(before);
        CHECK_FALSE(fixture.controller->ViewModel().isDirty);
        SECTION("source publication revokes output") {
            REQUIRE(fixture.controller->ExecutePCGDocument(before.identity.instance, Edit(before, 82)).HasValue());
            CHECK_FALSE(fixture.View().preview.overlay);
            CHECK(fixture.View().preview.phase == PCGPreviewPhase::Cancelled);
        }
        SECTION("A transferred spatial lease cannot displace the current preview") {
            auto inputs = CreatePCGPreviewSandbox().Value();
            auto spatial = std::move(inputs.spatial);
            REQUIRE_FALSE(inputs.spatial.IsValid());
            const auto rejected = fixture.controller->ReplacePCGPreviewInputs(inputs);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == PCGDocumentError(PCGDocumentCommandFailureReason::Invalid).code.Value());
            fixture.controller->UpdatePCGPreviews();
            CHECK(fixture.View().preview.overlay == overlay);
            CHECK(fixture.View().preview.phase == PCGPreviewPhase::Ready);
            inputs.spatial = std::move(spatial);
            REQUIRE(fixture.controller->ReplacePCGPreviewInputs(std::move(inputs)).HasValue());
            CHECK_FALSE(fixture.View().preview.overlay);
            fixture.Unchanged(before);
        }
        SECTION("provider replacement revokes output") {
            REQUIRE(fixture.controller->ReplacePCGPreviewInputs(CreatePCGPreviewSandbox().Value()).HasValue());
            CHECK_FALSE(fixture.View().preview.overlay);
            fixture.Unchanged(before);
        }
        SECTION("explicit clear revokes output") {
            fixture.Send(fixture.Request(PCGEditorAction::PreviewCancel));
            CHECK_FALSE(fixture.View().preview.overlay);
            fixture.Unchanged(before);
        }
        SECTION("reopen cannot inherit prior overlay") {
            REQUIRE(fixture.controller->ClosePCGDocument(before.identity.instance).HasValue());
            fixture.Open();
            CHECK(fixture.View().snapshot.session != before.session);
            CHECK_FALSE(fixture.View().preview.overlay);
        }
        REQUIRE(fixture.controller->ShutdownPCGDocuments(true).HasValue());
        CHECK(fixture.controller->ViewModel().pcgDocuments.empty());
        fixture.controller.reset();
        REQUIRE(detached.pcgCatalog);
        CHECK(detached.pcgCatalog->schemas.Generation() == overlay->candidate.Catalog().Generation());
        REQUIRE(detached.pcgDocuments.size() == 1);
        CHECK(detached.pcgDocuments.front().snapshot.revision == before.revision);
        CHECK(detached.pcgDocuments.front().preview.overlay == overlay);
    }

    TEST_CASE("PCG authoring Apply and history revoke previews while drafts never enter evaluator capture",
              "[unit][editor][pcg][preview][authoring][workspace]") {
        CanvasWorkspace fixture{true};
        const auto before = fixture.View().snapshot;
        const auto &schemas = fixture.EditorCatalog().schemas;
        auto draft = PCGGraphAuthoringDraft::Capture(before, schemas).Value();
        draft.values.deterministicSeed = before.source->Data().deterministicSeed + 1;
        const auto initial = RefreshPreview(fixture);
        CHECK(initial->candidate.Seed() == before.source->Data().deterministicSeed);
        CHECK(initial->candidate.Catalog().Generation() == schemas.Generation());
        fixture.Unchanged(before);  // A detached property draft is never a preview source.
        auto apply = fixture.Request(PCGEditorAction::ApplyProperties);
        apply.authoring = std::make_shared<const PCGGraphAuthoringDraft>(draft);
        fixture.Send(apply);
        REQUIRE_FALSE(fixture.View().error);
        REQUIRE_FALSE(fixture.View().preview.overlay);
        CHECK(fixture.View().preview.phase == PCGPreviewPhase::Cancelled);
        const auto applied = fixture.View().snapshot;
        CHECK(applied.revision == before.revision + 1);
        CHECK(RefreshPreview(fixture)->candidate.Seed() == draft.values.deterministicSeed);
        fixture.Send(fixture.Request(PCGEditorAction::Undo));
        REQUIRE_FALSE(fixture.View().error);
        REQUIRE_FALSE(fixture.View().preview.overlay);
        CHECK(fixture.View().snapshot.source->Data() == before.source->Data());
        CHECK(RefreshPreview(fixture)->candidate.Seed() == before.source->Data().deterministicSeed);
        fixture.Send(fixture.Request(PCGEditorAction::Redo));
        REQUIRE_FALSE(fixture.View().error);
        REQUIRE_FALSE(fixture.View().preview.overlay);
        CHECK(fixture.View().snapshot.source->Data() == applied.source->Data());
        const auto current = RefreshPreview(fixture);
        CHECK(current->candidate.Seed() == draft.values.deterministicSeed);
        auto cancelled = fixture.Request(PCGEditorAction::ApplyProperties);
        auto cancelledDraft = PCGGraphAuthoringDraft::Capture(fixture.View().snapshot, schemas).Value();
        ++cancelledDraft.values.deterministicSeed;
        cancelled.authoring = std::make_shared<const PCGGraphAuthoringDraft>(std::move(cancelledDraft));
        CancellationSource cancellation;
        cancelled.fence.cancellation = cancellation.Token();
        cancellation.RequestCancellation();
        fixture.Send(cancelled);
        REQUIRE(fixture.View().error);
        CHECK(fixture.View().preview.overlay == current);
        const auto source = fixture.View().snapshot;
        fixture.Send(fixture.Request(PCGEditorAction::PreviewCancel));
        REQUIRE_FALSE(fixture.View().error);
        CHECK_FALSE(fixture.View().preview.overlay);
        CHECK(fixture.View().preview.phase == PCGPreviewPhase::Cancelled);
        fixture.Unchanged(source);
    }

    TEST_CASE("Validation-only PCG composition keeps authoring available but rejects preview evaluation",
              "[unit][editor][pcg][preview][capability]") {
        CanvasWorkspace fixture{true, false};
        const auto before = fixture.View().snapshot;
        const auto &schemas = fixture.EditorCatalog().schemas;
        REQUIRE(schemas.IsValid());
        CHECK(schemas.Capabilities().granted.Contains(PCG::PCGCapability::Validation));
        CHECK_FALSE(schemas.Capabilities().granted.Contains(PCG::PCGCapability::EditorPreview));
        CHECK_FALSE(fixture.View().previewAvailable);
        auto draft = PCGGraphAuthoringDraft::Capture(before, schemas).Value();
        ++draft.values.deterministicSeed;
        auto apply = fixture.Request(PCGEditorAction::ApplyProperties);
        apply.authoring = std::make_shared<const PCGGraphAuthoringDraft>(draft);
        fixture.Send(apply);
        REQUIRE_FALSE(fixture.View().error);
        const auto applied = fixture.View().snapshot;
        CHECK(applied.source->Data().deterministicSeed == draft.values.deterministicSeed);
        fixture.Send(fixture.Request(PCGEditorAction::PreviewRefresh));
        REQUIRE(fixture.View().error);
        CHECK(fixture.View().error->code.Value() == PCGDocumentError(PCGDocumentCommandFailureReason::Unauthorized).code.Value());
        CHECK_FALSE(fixture.View().preview.overlay);
        fixture.Unchanged(applied);
    }

}  // namespace Horo::Editor
