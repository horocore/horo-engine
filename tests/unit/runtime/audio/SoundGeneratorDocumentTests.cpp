#include "Horo/Audio/AudioFrontend.h"
#include "Horo/Audio/GeneratorVoicePool.h"
#include "Horo/Audio/ScheduledAudioCommandBatch.h"
#include "Horo/Editor/SoundGeneratorDocument.h"
#include "MixerTestFixture.h"

#include <functional>

namespace {
    using namespace Horo::Tests::MixerFixture;
    using namespace Horo::Editor;

    const auto Key = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000661").Value();
    const auto Gate = IdOf<AudioEventId>(12);
    const auto Shape = IdOf<GeneratorNodeId>(1);
    const auto Gain = IdOf<GeneratorNodeId>(2);
    const auto Scale = IdOf<GeneratorNodeId>(3);
    const auto GainLink = IdOf<GeneratorLinkId>(2);
    const auto Instance = IdOf<DocumentInstanceId>(5);

    /** @brief The document must own all authoring input after these arrays expire. */
    std::unique_ptr<SoundGeneratorDocument> Document() {
        const DocumentIdentity identity{{DocumentKind::Asset, SourceDocumentId::Parse("audio/envelope.graph").Value()}, Instance};
        const std::array nodes{GeneratorNode{Scale, GeneratorScale{}}, GeneratorNode{Shape, GeneratorShape{Gate, {0, 0, 1, 0}}},
                               GeneratorNode{Gain, GeneratorConstant{0.25F}}};
        const std::array links{GeneratorLink{GainLink, Gain, Scale, 1}, GeneratorLink{IdOf<GeneratorLinkId>(1), Shape, Scale, 0}};
        const std::array outputs{Scale, Scale};
        GeneratorProfile profile{1, AudioSpeakerPreset::Stereo, 48'000, 16};
        profile.maximumNodes = 3;
        auto opened = SoundGeneratorDocument::Open(identity, {GeneratorAssetId::Create(Key).Value(), 9, 1, nodes, links, outputs}, profile);
        REQUIRE(opened.HasValue());
        return std::move(opened).Value();
    }

    /** @brief Render a retained version using a frontend gate and an ordinary stereo generator voice. */
    void CheckPreview(const std::shared_ptr<const CompiledSoundGenerator> &program, const float left, const float right,
                      const std::function<void()> &betweenBlocks = {}) {
        REQUIRE(program);
        auto pool = GeneratorVoicePool::Prepare(*program, {}, {Owner, 1, 1, 4096, 100'000}).Value();
        const AudioGeneratorRequest request{{Owner, 1, 3}, Key, program->Revision(), 15};
        const AudioCommandTarget target{AudioCommandTargetKind::ExactSampleFrame, 128, 2, 1};
        const AudioSampleClock clock{Owner, Scope.epoch, 2, 1, 128, 48'000, {1, 1}};
        ScheduledAudioCommandBatch batch;
        const std::array controls{AudioGeneratorValue{Gate, 1, 0}};
        REQUIRE(AudioFrontend::PrepareGeneratorBatch(*program, Scope, request, controls, target, batch));
        REQUIRE(pool.Start(request.voice, 8) == GeneratorVoiceStatus::Ready);
        Block block;
        const MixerVoiceInput output{request.voice, 1, 0, block.View()};
        const auto before = Horo::Tests::AllocationProbe::Count();
        const auto applied = pool.ApplyBatch(Scope, clock, batch);
        const auto rendered = pool.Render(output, 1, false);
        const auto allocated = Horo::Tests::AllocationProbe::Count() - before;
        CHECK(allocated == 0);
        REQUIRE(applied.status == GeneratorVoiceStatus::Ready);
        REQUIRE(rendered == GeneratorVoiceStatus::Rendered);
        if (betweenBlocks) {
            CHECK(block.left.front() == left);
            CHECK(block.right.front() == right);
            betweenBlocks();
            block.Fill(-9);
            REQUIRE(pool.Render(output, 1, false) == GeneratorVoiceStatus::Rendered);
        }
        for (std::size_t frame = 0; frame < block.left.size(); ++frame) {
            CHECK(block.left[frame] == left);
            CHECK(block.right[frame] == right);
        }
    }

    TEST_CASE("One generator gesture replays repeated property edits as a single preview revision", "[audio][authoring][generator]") {
        auto document = Document();
        const std::array<GeneratorEdit, 4> gesture{GeneratorNode{Gain, GeneratorConstant{0.5F}}, SetGeneratorOutput{1, Shape},
                                                   GeneratorNode{Gain, GeneratorConstant{0.75F}}, SetGeneratorOutput{1, Scale}};
        REQUIRE(document->Apply(Instance, 9, gesture).HasValue());
        const auto edited = document->Capture(Instance, 10);
        CheckPreview(edited, 0.75F, 0.75F, [&] {
            REQUIRE(document->Undo(Instance, 10).HasValue());
        });
        CHECK_FALSE(document->Capture(Instance, 10));
        CHECK(document->Undo(Instance, 11).HasError());
        const auto restored = document->Capture(Instance, 11);
        CheckPreview(restored, 0.25F, 0.25F, [&] {
            REQUIRE(document->Redo(Instance, 11).HasValue());
        });
        CHECK(document->Redo(Instance, 12).HasError());
        CheckPreview(document->Capture(Instance, 12), 0.75F, 0.75F);
    }

    TEST_CASE("Generator document recompiles atomic rewiring while pinned preview voices retain their version",
              "[audio][authoring][generator]") {
        auto document = Document();
        const auto original = document->Capture(Instance, 9);
        const auto replacement = IdOf<GeneratorNodeId>(4);
        const std::array<GeneratorEdit, 4> edits{Gain, GeneratorNode{replacement, GeneratorConstant{0.75F}},
                                                 GeneratorLink{GainLink, replacement, Scale, 1}, SetGeneratorOutput{0, Shape}};
        CheckPreview(original, 0.25F, 0.25F, [&] {
            REQUIRE(document->Apply(Instance, 9, edits).HasValue());
        });
        CHECK_FALSE(document->Capture(Instance, 9));
        CHECK_FALSE(document->Capture(IdOf<DocumentInstanceId>(6), 10));
        const auto changed = document->Capture(Instance, 10);
        CheckPreview(changed, 1, 0.75F);
        REQUIRE(document->Undo(Instance, 10).HasValue());
        CHECK(document->Source().nodes[1].id == Gain);
        CheckPreview(document->Capture(Instance, 11), 0.25F, 0.25F);
        REQUIRE(document->Redo(Instance, 11).HasValue());
        CheckPreview(document->Capture(Instance, 12), 1, 0.75F);
        document.reset();
        CheckPreview(original, 0.25F, 0.25F);
        CheckPreview(changed, 1, 0.75F);
    }

    TEST_CASE("Invalid generator edits preserve compiled preview and history with exact budget diagnostics",
              "[audio][authoring][generator]") {
        auto document = Document();
        const std::array<GeneratorEdit, 1> gain{GeneratorNode{Gain, GeneratorConstant{0.5F}}};
        REQUIRE(document->Apply(Instance, 9, gain).HasValue());
        REQUIRE(document->Undo(Instance, 10).HasValue());
        const auto current = document->Capture(Instance, 11);
        GeneratorBudgetRejection budget;
        const std::array<GeneratorEdit, 1> over{GeneratorNode{IdOf<GeneratorNodeId>(4), GeneratorWhiteNoise{}}};
        REQUIRE(document->Apply(Instance, 11, over, &budget).HasError());
        CHECK(budget.dimension == GeneratorBudget::Nodes);
        CHECK(budget.required == 4);
        CHECK(budget.available == 3);
        CHECK(budget.revision == 12);
        const std::array<GeneratorEdit, 2> cycle{gain.front(), GeneratorLink{IdOf<GeneratorLinkId>(1), Scale, Scale, 0}};
        CHECK(document->Apply(Instance, 11, cycle, &budget).HasError());
        CHECK(budget.dimension == GeneratorBudget::None);
        const std::array<GeneratorEdit, 1> dangling{GainLink};
        CHECK(document->Apply(Instance, 11, dangling).HasError());
        CHECK(document->Apply(Instance, 10, gain).HasError());
        CHECK(document->Redo(IdOf<DocumentInstanceId>(6), 11).HasError());
        CHECK(document->Capture(Instance, 11) == current);
        REQUIRE(document->Redo(Instance, 11).HasValue());
        CheckPreview(document->Capture(Instance, 12), 0.5F, 0.5F);
        REQUIRE(document->Undo(Instance, 12).HasValue());
        const std::array<GeneratorEdit, 2> reroute{GainLink, GeneratorLink{IdOf<GeneratorLinkId>(5), Gain, Scale, 1}};
        REQUIRE(document->Apply(Instance, 13, reroute).HasValue());
        CHECK(document->Redo(Instance, 14).HasError());
        REQUIRE(document->Undo(Instance, 14).HasValue());
        CHECK(document->Source().links[1].id == GainLink);
    }
}  // namespace
