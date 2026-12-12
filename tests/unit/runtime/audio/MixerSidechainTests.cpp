#include "MixerTestFixture.h"

#include "Horo/Audio/SidechainDuckNode.h"

using namespace Horo::Tests::MixerFixture;

namespace {
    /** @brief Bind the music insert to a voice detector through the host's strategy port. */
    class DuckFactory final : public IMixerDSPFactory {
    public:
        std::optional<AudioBusId> source{IdOf<AudioBusId>(5)};

        Result<MixerDSPStrategy> Create(const MixerEffectDescriptor &, const AudioProcessingFormat &format) override {
            const SidechainDuckSettings settings{-6.0F, 6.0206F, 0.0F, 0.0F};
            return Result<MixerDSPStrategy>::Success({std::make_unique<SidechainDuckNode>(format, settings, 16), 256, source});
        }
    };
}  // namespace

TEST_CASE("Sidechain reads the current post-fader tap without adding it to music", "[audio][mixer][sidechain]") {
    DuckFactory factory;
    auto asset = Asset(true);
    asset.buses[4].defaults.gainDb = -6.0206F;
    auto plan = Plan(asset, 1, &factory);
    Block music, voice, output;
    music.Fill(0.5F);
    voice.right[0] = 1.5F;
    voice.right[1] = 0.75F;
    std::array voices{Voice(*plan, music, 2, 1), Voice(*plan, voice, 5, 2)};
    REQUIRE(voices[1].busIndex < voices[0].busIndex);
    Publication publication(plan);
    const auto allocations = Horo::Tests::AllocationProbe::Count();
    const auto frees = Horo::Tests::AllocationProbe::FreeCount();
    const auto result = publication.AdoptAndRender(voices, output.View());
    const auto allocated = Horo::Tests::AllocationProbe::Count() - allocations;
    const auto freed = Horo::Tests::AllocationProbe::FreeCount() - frees;
    REQUIRE(result.status == MixerRenderStatus::Rendered);
    CHECK(allocated == 0);
    CHECK(freed == 0);
    CHECK(std::abs(output.left[0] - 0.25F) < 1e-6F);
    CHECK(std::abs(output.right[0] - 1.0F) < 1e-6F);
    CHECK(output.left[1] == 0.5F);
    CHECK(std::abs(output.right[1] - 0.875F) < 1e-6F);
    REQUIRE(publication.runtime->Render(Scope, nullptr, std::span(voices).first(1), output.View()).status == MixerRenderStatus::Rendered);
    CHECK(output.left[0] == 0.5F);
    CHECK(output.right[0] == 0.5F);
    ShutDown(*publication.runtime, output);
}

TEST_CASE("Sidechain rejects missing, cyclic and over-budget detector edges", "[audio][mixer][sidechain]") {
    DuckFactory factory;
    auto profile = Profile();
    SECTION("Port without a binding") {
        factory.source.reset();
    }
    SECTION("Unknown source") {
        factory.source = IdOf<AudioBusId>(99);
    }
    SECTION("Self feedback") {
        factory.source = IdOf<AudioBusId>(2);
    }
    SECTION("Feedback through master") {
        factory.source = IdOf<AudioBusId>(1);
    }
    SECTION("Voice already feeds master") {
        profile.maximumFanOut = 1;
    }
    CHECK(CompileMixerGraph(Asset(true), Identity(), profile, &factory).HasError());
}
