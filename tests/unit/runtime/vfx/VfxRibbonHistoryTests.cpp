#include "VfxRenderTestSupport.h"
#include "support/AllocationProbe.h"

namespace {
    using namespace Test::VfxRender;
    using Horo::Vfx::VfxExtractionStatus;

    VfxEmitterPreparation RibbonBinding() {
        auto binding = Binding(0);
        binding.mesh = {};
        binding.topology = VfxPrimitiveTopology::RibbonStrip;
        binding.ribbonBreakDistance = 2.0F;
        return binding;
    }

    TEST_CASE("Ribbon history breaks at teleports and survives extraction into a new frame", "[vfx][ribbon]") {
        const auto binding = RibbonBinding();
        const std::array bindings{binding};
        auto world = World(bindings);
        Populate(*world, binding, 4);
        auto particles = world->Particles(binding.effect, binding.emitter);
        REQUIRE(particles.HasValue());
        auto view = particles.Value()->View();
        REQUIRE(view.HasValue());
        view.Value().positionX[2] = 100;
        view.Value().positionX[3] = 100;
        const auto first = world->Extract(1, {}, 1);
        REQUIRE(first.report.status == VfxExtractionStatus::Complete);
        REQUIRE(first.snapshot.Instances().size() == 2);
        CHECK(first.snapshot.Instances()[0].particle == 2);
        CHECK(first.snapshot.Instances()[1].particle == 4);
        CHECK(first.snapshot.Instances()[0].position.z == -1.5F);
        CHECK(first.snapshot.Instances()[0].ribbonAxis.z == -1);
        view.Value().positionX[2] = 0;
        view.Value().positionX[3] = 0;
        const auto second = world->Extract(2, {}, 1);
        REQUIRE(second.snapshot.Instances().size() == 3);
        CHECK(first.snapshot.Instances()[1].position.x == 100);
    }

    TEST_CASE("Ribbon compaction skips missing samples and reset cannot bridge retained frames", "[vfx][ribbon]") {
        const auto binding = RibbonBinding();
        const std::array bindings{binding};
        auto world = World(bindings);
        Populate(*world, binding, 4);
        auto particles = world->Particles(binding.effect, binding.emitter);
        REQUIRE(particles.HasValue());
        auto &pool = *particles.Value();
        const auto removed = pool.HandleAt(1);
        REQUIRE(removed.HasValue());
        REQUIRE(pool.Kill(removed.Value()).HasValue());
        const auto before = world->Extract(1, {}, 1);
        REQUIRE(before.report.status == VfxExtractionStatus::Complete);
        REQUIRE(before.snapshot.Instances().size() == 1);
        CHECK(before.snapshot.Instances().front().particle == 4);
        REQUIRE(pool.Clear().HasValue());
        REQUIRE(pool.Spawn(ParticleSimulationId::Create(5).Value()).HasValue());
        auto view = pool.View();
        REQUIRE(view.HasValue());
        view.Value().positionZ[0] = -5;
        view.Value().sizeX[0] = 1;
        view.Value().sizeY[0] = 1;
        const auto after = world->Extract(2, {}, 1);
        REQUIRE(after.report.status == VfxExtractionStatus::Complete);
        CHECK(after.snapshot.Instances().empty());
        CHECK(before.snapshot.Instances().front().position.z == -3.5F);
    }

    TEST_CASE("Ribbon extraction reuses prepared storage at full particle capacity", "[vfx][ribbon]") {
        const auto binding = RibbonBinding();
        const std::array bindings{binding};
        auto world = World(bindings);
        Populate(*world, binding, binding.particles.capacity);
        std::size_t requests{};
        bool complete = true;
        {
            Horo::Tests::AllocationProbe::ScopedMeasurement measurement;
            for (std::uint64_t frame = 1; frame <= 128; ++frame) {
                const auto result = world->Extract(frame, {}, 1);
                complete = complete && result.report.status == VfxExtractionStatus::Complete &&
                           result.snapshot.Instances().size() == binding.particles.capacity - 1;
            }
            requests = measurement.Snapshot().requests;
        }
        CHECK(complete);
        CHECK(requests == 0);
    }
}  // namespace
