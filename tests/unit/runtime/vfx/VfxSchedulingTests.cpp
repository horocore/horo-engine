#include "Horo/Runtime/Render/RenderGraphExecutionErrors.h"
#include "VfxRenderTestSupport.h"
#include "support/AllocationProbe.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>
#include <limits>
#include <utility>

using namespace Horo;
using namespace Horo::Render;
using namespace Horo::Vfx;
using namespace Test::VfxRender;

TEST_CASE("Prepared per-view scheduling and draw rejection allocate no frame-hot storage", "[vfx][graph][allocation]") {
    const std::array bindings{Binding(0, VfxParticlePass::Translucent), Binding(1)};
    auto world = World(bindings);
    for (const auto &binding : bindings)
        Populate(*world, binding);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    const RenderFrontend &scheduler = *frontend;
    for (std::uint64_t view = 1; view <= 128; ++view) {
        auto builder = Builder();
        auto request = Request(*frontend, builder);
        request.view = view;
        VfxGraphSchedulingOutcome scheduled;
        std::size_t requests{};
        {
            Tests::AllocationProbe::ScopedMeasurement measurement;
            scheduled = scheduler.ScheduleVfx(builder, snapshot, request);
            requests = measurement.Snapshot().requests;
        }
        REQUIRE(scheduled.HasValue());
        CHECK(requests == 0);
        CHECK(scheduled.Value().drawCalls == 2);
    }
    auto rejectedBuilder = Builder();
    auto request = Request(*frontend, rejectedBuilder);
    request.remainingDrawCalls = 1;
    VfxGraphSchedulingOutcome rejected;
    std::size_t requests{};
    {
        Tests::AllocationProbe::ScopedMeasurement measurement;
        rejected = scheduler.ScheduleVfx(rejectedBuilder, snapshot, request);
        requests = measurement.Snapshot().requests;
    }
    CHECK(requests == 0);
    CHECK(rejected.FailureDescriptor() == &RenderGraphExecutionErrors::VfxDrawBudgetExceeded);
    const auto graph = std::move(rejectedBuilder).Finalize();
    REQUIRE(graph.HasValue());
    CHECK(graph.Value().Passes().size() == 3);
}

TEST_CASE("Prepared view leases enforce aggregate backpressure and survive frontend destruction", "[vfx][graph][lifetime]") {
    const std::array bindings{Binding(0, VfxParticlePass::Translucent)};
    auto world = World(bindings);
    Populate(*world, bindings[0]);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    REQUIRE(frontend->PrepareVfxScheduling({64, 2, 1'000'000}).HasValue());
    auto firstBuilder = Builder();
    auto firstRequest = Request(*frontend, firstBuilder);
    auto first = frontend->ScheduleVfx(firstBuilder, snapshot, firstRequest);
    REQUIRE(first.HasValue());
    auto secondBuilder = Builder();
    auto secondRequest = Request(*frontend, secondBuilder);
    secondRequest.view = 2;
    secondRequest.forward = {0, 0, 1};
    auto second = frontend->ScheduleVfx(secondBuilder, snapshot, secondRequest);
    REQUIRE(second.HasValue());
    const auto &firstOrder = *std::get<RenderGraphVfx>(first.Value().Workloads()[0].workload).order;
    const auto &secondOrder = *std::get<RenderGraphVfx>(second.Value().Workloads()[0].workload).order;
    REQUIRE(firstOrder.instances.size() == 2);
    CHECK(firstOrder.instances[0].instance == secondOrder.instances[1].instance);
    CHECK(firstOrder.view == 1);
    CHECK(secondOrder.view == 2);
    auto copy = first;
    first = {};
    auto thirdBuilder = Builder();
    auto thirdRequest = Request(*frontend, thirdBuilder);
    VfxGraphSchedulingOutcome blocked;
    std::size_t requests{};
    {
        Tests::AllocationProbe::ScopedMeasurement measurement;
        blocked = frontend->ScheduleVfx(thirdBuilder, snapshot, thirdRequest);
        requests = measurement.Snapshot().requests;
    }
    CHECK(requests == 0);
    CHECK(blocked.FailureDescriptor() == &RenderGraphExecutionErrors::VfxViewsRetained);
    CHECK(frontend->PrepareVfxScheduling({64, 3, 1'000'000}).HasError());
    copy = {};
    REQUIRE(frontend->ScheduleVfx(thirdBuilder, snapshot, thirdRequest).HasValue());
    frontend.reset();
    world.reset();
    const auto &retained = std::get<RenderGraphVfx>(second.Value().Workloads()[0].workload);
    CHECK(retained.order->view == 2);
    CHECK(retained.snapshot.Instances().size() == 2);
}

TEST_CASE("Released renderer views do not pin extraction frames and capacity failure preserves the recipe", "[vfx][graph][capacity]") {
    const std::array bindings{Binding(0)};
    auto budget = Budget();
    budget.frameSlots = 1;
    auto world = World(bindings, budget);
    Populate(*world, bindings[0]);
    auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    auto scheduled = frontend->ScheduleVfx(builder, snapshot, request);
    REQUIRE(scheduled.HasValue());
    snapshot = {};
    CHECK(world->Extract(2, {}, 1).report.status == VfxExtractionStatus::FramesRetained);
    scheduled = {};
    snapshot = world->Extract(2, {}, 1).snapshot;
    REQUIRE(snapshot.Frame() == 2);
    REQUIRE(frontend->PrepareVfxScheduling({1, 1, 1'000'000}).HasValue());
    auto limitedBuilder = Builder();
    auto limitedRequest = Request(*frontend, limitedBuilder);
    limitedRequest.frame = 2;
    VfxGraphSchedulingOutcome limited;
    std::size_t requests{};
    {
        Tests::AllocationProbe::ScopedMeasurement measurement;
        limited = frontend->ScheduleVfx(limitedBuilder, snapshot, limitedRequest);
        requests = measurement.Snapshot().requests;
    }
    CHECK(requests == 0);
    CHECK(limited.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSchedulingCapacity);
    auto graph = std::move(limitedBuilder).Finalize();
    REQUIRE(graph.HasValue());
    CHECK(graph.Value().Passes().size() == 3);
}

TEST_CASE("Closed or moved live particle buffers reject extraction without allocation", "[vfx][allocation][lifecycle]") {
    const bool moveStorage = GENERATE(false, true);
    const std::array bindings{Binding(0)};
    auto world = World(bindings);
    Populate(*world, bindings[0]);
    auto borrowed = world->Particles(bindings[0].effect, bindings[0].emitter);
    REQUIRE(borrowed.HasValue());
    CpuParticleBuffer &buffer = *borrowed.Value();
    CpuParticleSoAConstView view;
    CpuParticleHandle handle;
    REQUIRE(buffer.TryReadView(view) == CpuParticleReadStatus::Complete);
    REQUIRE(buffer.TryHandleAt(0, handle) == CpuParticleReadStatus::Complete);
    std::unique_ptr<CpuParticleBuffer> parked;
    if (moveStorage)
        parked = std::make_unique<CpuParticleBuffer>(std::move(buffer));
    else
        REQUIRE(buffer.Shutdown().HasValue());

    VfxExtractionReport report;
    CpuParticleReadStatus viewStatus{};
    CpuParticleReadStatus identityStatus{};
    std::size_t requests{};
    {
        Tests::AllocationProbe::ScopedMeasurement measurement;
        viewStatus = buffer.TryReadView(view);
        identityStatus = buffer.TryHandleAt(0, handle);
        report = world->Extract(1, {}, 1).report;
        requests = measurement.Snapshot().requests;
    }
    CHECK(requests == 0);
    CHECK(viewStatus == CpuParticleReadStatus::ShutDown);
    CHECK(identityStatus == CpuParticleReadStatus::ShutDown);
    CHECK(view.positionX.empty());
    CHECK_FALSE(handle.IsValid());
    CHECK(report.status == VfxExtractionStatus::InvalidParticleData);
    const auto projectedView = std::as_const(buffer).View();
    const auto projectedHandle = buffer.HandleAt(0);
    REQUIRE(projectedView.HasError());
    REQUIRE(projectedHandle.HasError());
    CHECK(projectedView.ErrorValue().code.Value() == VfxErrors::ParticleBufferShutDown.code.Value());
    CHECK(projectedHandle.ErrorValue().code.Value() == VfxErrors::ParticleBufferShutDown.code.Value());
}

TEST_CASE("Translucent sort budget rejects the whole view and permits an exact retry", "[vfx][graph]") {
    const std::array bindings{Binding(0, VfxParticlePass::Translucent), Binding(1)};
    auto world = World(bindings);
    for (const auto &binding : bindings)
        Populate(*world, binding);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    SECTION("Per-view instance cap") {
        request.maximumSortInstances = 1;
    }
    SECTION("Exhausted wall time") {
        request.sortBudgetNanoseconds = 0;
    }
    VfxGraphSchedulingOutcome rejected;
    std::size_t allocations{};
    {
        Tests::AllocationProbe::ScopedMeasurement measurement;
        rejected = frontend->ScheduleVfx(builder, snapshot, request);
        allocations = measurement.Snapshot().requests;
    }
    CHECK(allocations == 0);
    REQUIRE(rejected.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
    const auto evidence = rejected.SortBudgetEvidence();
    REQUIRE(evidence);
    CHECK(evidence->frame == request.frame);
    CHECK(evidence->view == request.view);
    CHECK(evidence->viewGeneration == request.viewGeneration);
    CHECK(evidence->keys == 2);
    CHECK(evidence->maximumKeys == request.maximumSortInstances);
    CHECK(evidence->deadlineNanoseconds == request.sortBudgetNanoseconds);
    CHECK(evidence->elapsedNanoseconds.has_value() == request.sortBudgetNanoseconds.has_value());
    CHECK(evidence->limit == (request.sortBudgetNanoseconds ? VfxSortLimit::CpuTime : VfxSortLimit::Instances));
    REQUIRE(rejected.SortBudgetBatch());
    CHECK(rejected.SortBudgetBatch()->effectSlot == bindings[0].effect.slot);
    request.sortBudgetNanoseconds.reset();
    request.maximumSortInstances = 2;
    const auto admitted = frontend->ScheduleVfx(builder, snapshot, request);
    REQUIRE(admitted.HasValue());
    CHECK(admitted.Value().instances == 4);
    CHECK_FALSE(admitted.SortBudgetEvidence());
    CHECK(admitted.Value().sortedInstances == 2);
    CHECK(admitted.Value().drawCalls == 2);
}

TEST_CASE("A staged frame shares CPU sort limits across independent view graphs", "[vfx][graph][sort]") {
    const std::array bindings{Binding(0, VfxParticlePass::Translucent), Binding(1)};
    auto world = World(bindings);
    for (const auto &binding : bindings)
        Populate(*world, binding);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto first = Builder();
    auto second = Builder();
    auto request = Request(*frontend, first);
    auto other = Request(*frontend, second);
    other.view = 2;
    constexpr std::uint64_t ample = 1'000'000'000;
    auto frame = frontend->BeginFrame({.frameNumber = 1, .outputExtent = {16, 16}}, {.cpuKeys = 2, .cpuNanoseconds = ample});
    REQUIRE(frame.HasValue());
    request.remainingDrawCalls = 1;
    const auto rejectedDraw = frontend->ScheduleVfx(first, snapshot, request);
    REQUIRE(rejectedDraw.FailureDescriptor() == &RenderGraphExecutionErrors::VfxDrawBudgetExceeded);
    request.remainingDrawCalls = 2;
    const auto accepted = frontend->ScheduleVfx(first, snapshot, request);
    REQUIRE(accepted.HasValue());
    REQUIRE(accepted.Value().sortNanoseconds);
    CHECK(accepted.Value().sortedInstances == 2);
    auto moved = std::move(frame).Value();
    const auto rejected = frontend->ScheduleVfx(second, snapshot, other);
    REQUIRE(rejected.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
    const auto evidence = rejected.SortBudgetEvidence();
    REQUIRE(evidence);
    CHECK(evidence->view == other.view);
    CHECK(evidence->maximumKeys == 0);
    REQUIRE(evidence->deadlineNanoseconds);
    CHECK(*evidence->deadlineNanoseconds <= ample - *accepted.Value().sortNanoseconds);
    CHECK_FALSE(evidence->elapsedNanoseconds);
}

TEST_CASE("A zero frame deadline blocks alpha while additive draws stay unmetered", "[vfx][graph][sort]") {
    const auto blend = GENERATE(VfxParticlePass::Translucent, VfxParticlePass::Additive);
    const std::array bindings{Binding(0, blend)};
    auto world = World(bindings);
    Populate(*world, bindings.front());
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    request.sortBudgetNanoseconds = 1'000'000'000;
    auto frame = frontend->BeginFrame({.frameNumber = 1, .outputExtent = {16, 16}}, {.cpuKeys = 2, .cpuNanoseconds = 0});
    REQUIRE(frame.HasValue());
    const auto outcome = frontend->ScheduleVfx(builder, snapshot, request);
    if (blend == VfxParticlePass::Additive) {
        REQUIRE(outcome.HasValue());
        CHECK_FALSE(outcome.Value().sortNanoseconds);
        return;
    }
    REQUIRE(outcome.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
    const auto evidence = outcome.SortBudgetEvidence();
    REQUIRE(evidence);
    CHECK(evidence->limit == VfxSortLimit::CpuTime);
    CHECK(evidence->deadlineNanoseconds == 0);
    CHECK(evidence->elapsedNanoseconds.has_value());
}

TEST_CASE("Alpha admission rejects the first excess batch before computing depth keys", "[vfx][graph][sort]") {
    const std::array bindings{Binding(0, VfxParticlePass::Translucent), Binding(1), Binding(2, VfxParticlePass::Translucent),
                              Binding(3, VfxParticlePass::Translucent)};
    auto world = World(bindings);
    for (const auto &binding : bindings)
        Populate(*world, binding);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    request.maximumSortInstances = 2;
    request.sortBudgetNanoseconds = 0;
    // Finite inputs whose dot product would overflow if the denied view reached key construction.
    constexpr auto far = std::numeric_limits<float>::max();
    request.camera = {far, 0, far};
    request.forward = {0.70710677F, 0, 0.70710677F};
    const auto denied = frontend->ScheduleVfx(builder, snapshot, request);
    REQUIRE(denied.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
    REQUIRE(denied.SortBudgetBatch());
    CHECK(denied.SortBudgetBatch()->effectSlot == bindings[2].effect.slot);
    const auto evidence = denied.SortBudgetEvidence();
    REQUIRE(evidence);
    CHECK(evidence->keys == 6);
    CHECK(evidence->limit == VfxSortLimit::Instances);
    CHECK_FALSE(evidence->elapsedNanoseconds);
    request.maximumSortInstances = 6;
    request.sortBudgetNanoseconds.reset();
    CHECK(frontend->ScheduleVfx(builder, snapshot, request).FailureDescriptor() == &RenderGraphExecutionErrors::InvalidGraph);
    request.camera = {};
    REQUIRE(frontend->ScheduleVfx(builder, snapshot, request).HasValue());
}

TEST_CASE("Equal depth particles retain canonical identity order across constant radix digits", "[vfx][graph][sort]") {
    const std::array bindings{Binding(257, VfxParticlePass::Translucent), Binding(1, VfxParticlePass::Translucent)};
    auto world = World(bindings);
    for (const auto &binding : bindings)
        Populate(*world, binding, 2);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    request.forward = {1, 0, 0};
    const auto result = frontend->ScheduleVfx(builder, snapshot, request);
    REQUIRE(result.HasValue());
    const auto &refs = std::get<RenderGraphVfx>(result.Value().Workloads().front().workload).order->instances;
    REQUIRE(refs.size() == 4);
    for (std::size_t i = 0; i < refs.size(); ++i) {
        CHECK(snapshot.Batches()[refs[i].batch].id.effectSlot == (i < 2 ? 1 : 257));
        CHECK(snapshot.Instances()[refs[i].instance].particle == i % 2 + 1);
    }
}

TEST_CASE("One translucent key consumes the CPU deadline while additive particles are exempt", "[vfx][graph][sort]") {
    const auto pass = GENERATE(VfxParticlePass::Translucent, VfxParticlePass::Additive);
    const std::array bindings{Binding(0, pass)};
    auto world = World(bindings);
    Populate(*world, bindings.front(), 1);
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    request.sortBudgetNanoseconds = 0;
    const auto result = frontend->ScheduleVfx(builder, snapshot, request);
    if (pass == VfxParticlePass::Additive) {
        REQUIRE(result.HasValue());
        CHECK(result.Value().sortedInstances == 0);
        CHECK_FALSE(result.SortBudgetEvidence());
    } else {
        REQUIRE(result.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
        const auto evidence = result.SortBudgetEvidence();
        REQUIRE(evidence);
        CHECK(evidence->limit == VfxSortLimit::CpuTime);
        CHECK(evidence->keys == 1);
        CHECK(evidence->elapsedNanoseconds.has_value());
    }
}

TEST_CASE("A compacted translucent emitter restores the particle tie order before sorting by depth", "[vfx][graph][sort]") {
    const std::array bindings{Binding(0, VfxParticlePass::Translucent)};
    auto world = World(bindings);
    Populate(*world, bindings.front(), 4);
    auto *particles = world->Particles(bindings.front().effect, bindings.front().emitter).Value();
    REQUIRE(particles->Kill(particles->HandleAt(0).Value()).HasValue());
    const auto snapshot = world->Extract(1, {}, 1).snapshot;
    REQUIRE(snapshot.Instances().size() == 3);
    REQUIRE(snapshot.Instances().front().particle == 4);
    auto frontend = Frontend();
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    request.forward = {1, 0, 0};
    const auto result = frontend->ScheduleVfx(builder, snapshot, request);
    REQUIRE(result.HasValue());
    const auto &refs = std::get<RenderGraphVfx>(result.Value().Workloads().front().workload).order->instances;
    REQUIRE(refs.size() == 3);
    for (std::size_t index = 0; index < refs.size(); ++index)
        CHECK(snapshot.Instances()[refs[index].instance].particle == index + 2);
}

TEST_CASE("An isolated alpha batch reserves one draw per uniform block at each CPU sort ceiling", "[vfx][graph][sort]") {
    const auto count = GENERATE(128U, 129U, 8192U, 16384U, 32768U);
    const auto draws = static_cast<std::uint32_t>((count + MaximumVfxDrawInstances - 1) / MaximumVfxDrawInstances);
    auto binding = Binding(0, VfxParticlePass::Translucent);
    binding.particles.capacity = count;
    constexpr auto storage = 64U * 1024U * 1024U;
    auto world = World(std::array{binding}, {1, count, draws, 2, storage});
    Populate(*world, binding, count);
    auto particles = world->Particles(binding.effect, binding.emitter).Value()->View().Value();
    for (std::uint32_t index = 0; index < count; ++index)
        particles.positionZ[index] = -static_cast<float>(1 + ((index * 2654435761U) % count));
    const auto extracted = world->Extract(1, {}, 1);
    REQUIRE(extracted.report.status == VfxExtractionStatus::Complete);
    CHECK(extracted.report.reservedDrawCalls == draws);
    auto frontend = Frontend();
    REQUIRE(frontend->PrepareVfxScheduling({count, 1, storage}).HasValue());
    auto builder = Builder();
    auto request = Request(*frontend, builder);
    request.maximumInstances = count;
    request.maximumSortInstances = count;
    request.remainingDrawCalls = draws;
    const auto result = frontend->ScheduleVfx(builder, extracted.snapshot, request);
    REQUIRE(result.HasValue());
    CHECK(result.Value().drawCalls == draws);
    CHECK(result.Value().sortedInstances == count);
    const auto &refs = std::get<RenderGraphVfx>(result.Value().Workloads().front().workload).order->instances;
    REQUIRE(refs.size() == count);
    CHECK(std::ranges::is_sorted(refs, {}, &VfxDrawReference::depthKey));
}

TEST_CASE("CPU extraction accounts for each extra uniform block in every material pass", "[vfx][graph][budget]") {
    const auto pass = GENERATE(VfxParticlePass::Additive, VfxParticlePass::Opaque, VfxParticlePass::Masked);
    constexpr auto count = static_cast<std::uint32_t>(MaximumVfxDrawInstances + 1);
    const auto draws = pass == VfxParticlePass::Additive ? 2U : 6U;
    auto binding = Binding(0, pass);
    binding.particles.capacity = count;
    const auto exact = GENERATE(false, true);
    auto world = World(std::array{binding}, {2, count, exact ? draws : draws - 1, 2, 1'000'000});
    Populate(*world, binding, count);
    const auto extracted = world->Extract(1, {}, 1);
    CHECK(extracted.report.status == (exact ? VfxExtractionStatus::Complete : VfxExtractionStatus::BudgetExceeded));
    CHECK(extracted.report.reservedDrawCalls == (exact ? draws : 0));
    CHECK(extracted.snapshot.Instances().size() == (exact ? count : 0));
}
