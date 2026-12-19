#include "Horo/Audio/AudioErrors.h"
#include "Horo/Editor/MixerAssetDocument.h"
#include "MixerTestFixture.h"

#include <utility>

namespace {
    namespace MF = Horo::Tests::MixerFixture;
    using Horo::Editor::MixerAssetDocument;
    using Horo::Editor::MixerDocumentCommand;
    using Horo::Editor::MixerDocumentSnapshot;

    MixerAssetDocument OpenDocument() {
        auto source = Editor::SourceDocumentId::Parse("audio/preview.mixer");
        REQUIRE(source.HasValue());
        const Editor::DocumentIdentity session{{Editor::DocumentKind::Asset, std::move(source).Value()},
                                               MF::IdOf<Editor::DocumentInstanceId>(19)};
        auto document = MixerAssetDocument::Open(session, MakeDefaultMixerAsset());
        REQUIRE(document.HasValue());
        return std::move(document).Value();
    }

    MixerDocumentSnapshot Capture(const MixerAssetDocument &document) {
        auto captured = document.Snapshot();
        REQUIRE(captured.HasValue());
        REQUIRE(captured.Value().Revision() == document.Revision());
        return std::move(captured).Value();
    }

    // Undo restores a semantic state, but each successful commit requires a new source revision and graph generation.
    MixerPlanIdentity Pinned(const MixerDocumentSnapshot &snapshot, const std::uint64_t generation) {
        auto identity = MF::Identity(generation);
        identity.assetRevision = snapshot.Revision();
        return identity;
    }

    std::unique_ptr<MixerRenderPlan> Build(const MixerDocumentSnapshot &snapshot, const std::uint64_t generation) {
        const auto pinned = Pinned(snapshot, generation);
        auto compiled = CompileMixerGraph(snapshot.Asset(), pinned, MF::Profile());
        REQUIRE(compiled.HasValue());
        REQUIRE(compiled.Value()->Identity() == pinned);
        return std::move(compiled).Value();
    }

    /** @brief Halve the preview bus amplitude while preserving the other authored defaults. */
    auto HalfGain(const MixerDocumentSnapshot &original) {
        const auto &bus = original.Asset().buses[1];
        auto defaults = bus.defaults;
        defaults.gainDb = -6.0206F;
        return std::array<MixerDocumentCommand, 1>{Editor::EditMixerBus{bus.id, bus.displayName, bus.layout, defaults}};
    }

    struct Preview final {
        std::unique_ptr<MixerGraphRuntime> runtime = MF::Runtime();
        AudioCommandStaging staging = MF::Staging();
        MF::Block input, output;
        std::array<MixerVoiceInput, 1> voices{};
        std::uint64_t active{};
        float level{};

        Preview() {
            input.Fill(0.5F);
        }

        void Render(const AudioCommandRecord *record, const std::uint64_t generation, const float from, const float to) {
            const auto before = Tests::AllocationProbe::Count();
            const auto frees = Tests::AllocationProbe::FreeCount();
            const auto rendered = runtime->Render(MF::Scope, record, voices, output.View());
            const auto after = Tests::AllocationProbe::Count();
            const auto released = Tests::AllocationProbe::FreeCount();
            REQUIRE(rendered.status == MixerRenderStatus::Rendered);
            CHECK(rendered.generation == generation);
            CHECK(after == before);
            CHECK(released == frees);
            if (record)
                CHECK(rendered.acknowledgedSequence == record->sequence);
            for (std::size_t frame = 0; frame < output.left.size(); ++frame) {
                const auto expected = frame < 4 ? from + (to - from) * static_cast<float>(frame + 1) / 4 : to;
                CHECK(std::abs(output.left[frame] - expected) < 2e-6F);
                CHECK(output.right[frame] == output.left[frame]);
            }
        }

        void Publish(const MixerDocumentSnapshot &snapshot, const std::uint64_t generation, const float target) {
            auto plan = Build(snapshot, generation);
            const auto next = MF::Voice(*plan, input);
            const auto identity = Pinned(snapshot, generation);
            const auto admitted =
                active ? runtime->PublishReload(plan, identity, staging, active, 4) : runtime->Publish(plan, identity, staging);
            REQUIRE(admitted.status == AudioCommandStagingStatus::Ok);
            REQUIRE_FALSE(plan);
            const auto record = MF::ConsumePublished(staging);
            REQUIRE(record.sequence == admitted.sequence);
            // Dequeuing the edit alone must neither replace the current graph nor retire its voices.
            REQUIRE(runtime->Reconcile().generation == active);
            if (active)
                Render(nullptr, active, level, level);
            voices[0] = next;
            Render(&record, generation, active ? level : target, target);
            REQUIRE(runtime->Reconcile().generation == generation);
            active = generation;
            level = target;
        }

        void CheckUnchanged() {
            REQUIRE(staging.Pump(1).published == 0);
            REQUIRE(runtime->Reconcile().generation == active);
            Render(nullptr, active, level, level);
        }
    };
}  // namespace

TEST_CASE("Mixer document edits, undo and redo publish only validated revisions at audio boundaries", "[audio][mixer][workflow]") {
    auto document = OpenDocument();
    const auto original = Capture(document);
    Preview preview;
    preview.Publish(original, 10, 0.5F);

    const auto change = HalfGain(original);
    REQUIRE(document.Execute(original.Revision(), change).HasValue());
    const auto edited = Capture(document);
    REQUIRE(edited.Identity() == original.Identity());
    REQUIRE(edited.State() != original.State());
    REQUIRE(edited.Revision() > original.Revision());
    REQUIRE(original.Asset().buses[1].defaults.gainDb == 0);
    preview.Publish(edited, 11, 0.25F);

    auto late = Build(edited, 12);
    REQUIRE(document.Undo(edited.Revision()).HasValue());
    const auto undone = Capture(document);
    REQUIRE(undone.State() == original.State());
    REQUIRE(undone.Revision() > edited.Revision());
    const auto rejected = preview.runtime->PublishReload(late, Pinned(undone, 12), preview.staging, preview.active, 4);
    REQUIRE(rejected.status == AudioCommandStagingStatus::InvalidCommand);
    REQUIRE(late);
    preview.CheckUnchanged();
    preview.Publish(undone, 12, 0.5F);

    const auto stale = document.Execute(edited.Revision(), change);
    REQUIRE(stale.HasError());
    CHECK(stale.ErrorValue().code.Value() == Editor::MixerDocumentErrors::StaleRevision.code.Value());
    // A gain edit followed by a broken primary route must not publish the gain or erase redo.
    const std::array<MixerDocumentCommand, 2> invalid{change.front(), Editor::RemoveMixerRoute{original.Asset().routes.front().id}};
    const auto broken = document.Execute(undone.Revision(), invalid);
    REQUIRE(broken.HasError());
    CHECK(broken.ErrorValue().code.Value() == AudioErrors::MixerAssetSchemaInvalid.code.Value());
    REQUIRE(document.Revision() == undone.Revision());
    REQUIRE(Capture(document).Asset() == undone.Asset());
    REQUIRE(document.CanRedo());
    preview.CheckUnchanged();

    REQUIRE(document.Redo(undone.Revision()).HasValue());
    const auto redone = Capture(document);
    REQUIRE(redone.State() == edited.State());
    REQUIRE(redone.Revision() > undone.Revision());
    preview.Publish(redone, 13, 0.25F);
    REQUIRE(document.Close(Editor::MixerDocumentDiscardPolicy::DiscardChanges).HasValue());
    preview.CheckUnchanged();
    MF::ShutDown(*preview.runtime, preview.output);
}

TEST_CASE("Undo retains its mixer plan until the pending edit finishes rendering", "[audio][mixer][workflow]") {
    auto document = OpenDocument();
    const auto original = Capture(document);
    Preview preview;
    preview.Publish(original, 10, 0.5F);
    const auto change = HalfGain(original);
    REQUIRE(document.Execute(original.Revision(), change).HasValue());
    const auto edited = Capture(document);
    auto edit = Build(edited, 11);
    const auto editedVoice = MF::Voice(*edit, preview.input);
    const auto pending = preview.runtime->PublishReload(edit, Pinned(edited, 11), preview.staging, 10, 4);
    REQUIRE(pending.status == AudioCommandStagingStatus::Ok);
    const auto editRecord = MF::ConsumePublished(preview.staging);
    REQUIRE(editRecord.sequence == pending.sequence);

    REQUIRE(document.Undo(edited.Revision()).HasValue());
    const auto undone = Capture(document);
    REQUIRE(undone.State() == original.State());
    auto undo = Build(undone, 12);
    const auto identity = Pinned(undone, 12);
    const auto busy = preview.runtime->PublishReload(undo, identity, preview.staging, 10, 4);
    REQUIRE(busy.status == AudioCommandStagingStatus::Busy);
    REQUIRE(undo);
    preview.CheckUnchanged();

    preview.voices[0] = editedVoice;
    preview.Render(&editRecord, 11, 0.5F, 0.25F);
    REQUIRE(preview.runtime->Reconcile().generation == 11);
    const auto restoredVoice = MF::Voice(*undo, preview.input);
    const auto retry = preview.runtime->PublishReload(undo, identity, preview.staging, 11, 4);
    REQUIRE(retry.status == AudioCommandStagingStatus::Ok);
    REQUIRE_FALSE(undo);
    const auto undoRecord = MF::ConsumePublished(preview.staging);
    CHECK(undoRecord.sequence == retry.sequence);
    CHECK(undoRecord.sequence > editRecord.sequence);
    preview.voices[0] = restoredVoice;
    preview.Render(&undoRecord, 12, 0.25F, 0.5F);
    CHECK(preview.runtime->Reconcile().generation == 12);
    CHECK(document.CanRedo());
    MF::ShutDown(*preview.runtime, preview.output);
}
