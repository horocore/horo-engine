#include "Horo/Runtime/Render/VfxFrameUpload.h"
#include "VfxGpuProtocolProvider.h"
#include "support/AllocationProbe.h"

#include <catch2/generators/catch_generators.hpp>
#include <thread>

namespace Horo::Render::ProtocolFake {
    namespace {
        using Vfx::GpuParticleSimulator;
        using Vfx::GpuParticleStepStatus;

        struct Attempt final {
            bool scheduled{}, dispatched{}, executed{}, presented{};
            std::string error;
        };

        struct Drained final {
            std::array<GpuVfxStepAcknowledgement, 64> acknowledgements;
            std::array<GpuParticleStepStatus, 64> statuses;
            std::size_t count{};
        };

        /** @brief Drives real public frontend admission; the clearly named provider below is protocol-only and never GPU evidence. */
        class Fixture final {
        public:
            explicit Fixture(bool observe = false, bool bindColdLifetime = true, Vfx::ParticleSortMode mode = Vfx::ParticleSortMode::None)
                : frontend(Create(audit)) {
                auto info = seed.Info();
                auto source = seed.Source();
                source.sortMode = mode;
                if (mode == Vfx::ParticleSortMode::ByDistance)
                    info.requiredFeatures = Vfx::GpuParticleRequiredFeature::SortedTransparency;
                if (observe) {
                    const auto bytes = 2 * VfxGpuObservationWords::Bytes;
                    Value(frontend->PrepareVfxGpuReadbackStorage({bytes, bytes, bytes, 16, 1}, {1, bytes, 16}, 1024U * 1024U,
                                                                 std::chrono::seconds{5}));
                    source.gpuReadback =
                        {true,  1, VfxGpuReadbackPurpose::DiagnosticsCapture, VfxGpuReadbackRequirement::RequiredForVisualEffect, 1, 2,
                         bytes, 1};
                }
                logical = Value(GpuParticleSimulator::Create(Vfx::Tests::CookGpuParticleSource(source), info));
                CHECK(logical->Preparation().descriptor.readback == source.gpuReadback);
                Prepare(bindColdLifetime);
                color = Value(frontend->CreateTexture({.extent = {16, 16}, .usage = RenderTextureUsage::RenderAttachment})).handle;
                Value(frontend->ProcessResourceRequests());
                const auto issued = Value(Detail::RenderFrontendResourceAccess::QueueAssignments(*frontend));
                queues.assign(issued.begin(), issued.end());
            }

            ~Fixture() {
                (void)logical->Shutdown();
                if (frontend->BeginShutdown().HasError())
                    std::terminate();
                const auto drained = frontend->PollDrain();
                if (drained.HasError() || drained.Value() != RenderBackendDrainProgress::Drained)
                    std::terminate();
            }

            /** @brief Retries only an exact pending real-registry cold preparation transaction. */
            void Prepare(bool lifetime) {
                for (unsigned retry = 0; retry < 8; ++retry) {
                    auto prepared = frontend->PrepareVfxGpuSimulation(logical->Preparation(), {},
                                                                      lifetime ? logical->LifetimeCancellation() : CancellationToken{});
                    if (prepared.HasValue()) {
                        receipt = std::move(prepared).Value();
                        REQUIRE(logical->Activate(receipt).HasValue());
                        return;
                    }
                    REQUIRE(ErrorChainContains(prepared.ErrorValue(), VfxFrameErrors::Pending.domain, VfxFrameErrors::Pending.code));
                    Value(frontend->ProcessResourceRequests());
                }
                FAIL("Bounded fake-protocol resource preparation did not complete.");
            }

            /** @brief Creates immutable logical work without native dispatch or physics replay. */
            void Next(std::uint64_t tick = 0) {
                REQUIRE(logical->PrepareStep(tick, .25F).HasValue());
            }

            /** @brief Applies only acknowledgements minted by the real frontend from fake provider protocol facts. */
            Drained Drain() {
                Drained result;
                result.count = Value(frontend->DrainVfxGpuAcknowledgements(result.acknowledgements));
                for (std::size_t i = 0; i < result.count; ++i)
                    result.statuses[i] = logical->ApplyAcknowledgement(result.acknowledgements[i]);
                return result;
            }

            /** @brief Uses actual frontend graph and issued submission admission while controlling protocol-only outcomes. */
            Attempt Run(bool dispatch = true, bool present = true, bool tamper = false, bool includeWork = true) {
                auto frame = Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}}));
                auto builder =
                    Value(RenderGraphBuilder::Create({.maxPasses = 8, .maxResources = 8, .maxUsages = 16, .maxDependencies = 16}));
                const auto target = Value(builder.ImportTexture(color, RenderGraphResourceClass::Persistent));
                const auto anchor = Value(builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics));
                const auto output = Value(builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics));
                REQUIRE(builder.AddUsage({anchor, target, RenderGraphAccess::Write, RenderGraphUsageKind::ColorAttachment}).HasValue());
                const auto contribution = frame.ScheduleVfxGpu(builder, Request(target, anchor, output, includeWork));
                if (contribution.HasError())
                    return {.error = contribution.ErrorValue().code.Value()};
                Attempt result{.scheduled = true, .dispatched = contribution.Value().dispatched};
                if (!dispatch)
                    return result;
                auto plan = Compile(builder, contribution.Value(), target, anchor, output);
                if (tamper)
                    for (auto &record : plan.workloads)
                        if (auto *compute = std::get_if<RenderGraphVfxGpuCompute>(&record.workload))
                            compute->work.deltaSeconds = .125F;
                const auto issued = Value(frame.ReserveSubmission(RenderQueueRole::Graphics, contribution.Value().RequiredWaits()));
                const std::array submissions{RenderGraphQueueSubmission{issued, {0, plan.graph.Passes().size()}}};
                const auto encoded = frame.ExecuteSubmittedGraph(plan.graph, plan.workloads, submissions);
                if (encoded.HasError()) {
                    result.error = encoded.ErrorValue().code.Value();
                    return result;
                }
                result.executed = true;
                if (!present)
                    return result;
                const auto submitted = frame.Present();
                result.presented = submitted.HasValue();
                if (submitted.HasError())
                    result.error = submitted.ErrorValue().code.Value();
                return result;
            }

            /** @brief Issues a real unrelated frontend submission to exercise bounded fake global history. */
            void UnrelatedFrame() {
                auto frame = Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}}));
                auto builder = Value(RenderGraphBuilder::Create({.maxPasses = 1, .maxResources = 1, .maxUsages = 1}));
                const auto target = Value(builder.ImportTexture(color, RenderGraphResourceClass::Persistent));
                const auto pass = Value(builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics));
                REQUIRE(builder.AddUsage({pass, target, RenderGraphAccess::Write, RenderGraphUsageKind::ColorAttachment}).HasValue());
                const auto graph = Value(builder.Finalize());
                const auto schedule = Value(CompileRenderGraph(graph));
                const std::array initial{RenderGraphImportedState{target, {}, RenderGraphInitialContents::Discarded}};
                const auto sync = Value(SynthesizeRenderGraphSynchronization(graph, schedule, queues, initial));
                const auto compiled = Value(CompileRenderGraphExecution(graph, schedule, sync, queues));
                const std::array work{RenderGraphPassWorkload{pass, RenderGraphColorAttachment{target, {}}}};
                const auto issued = Value(frame.ReserveSubmission(RenderQueueRole::Graphics));
                const std::array submissions{RenderGraphQueueSubmission{issued, {0, 1}}};
                REQUIRE(frame.ExecuteSubmittedGraph(compiled, work, submissions).HasValue());
                REQUIRE(frame.Present().HasValue());
            }

            /** @brief A rejected view can retry the same simulation generation and graph without losing its pending step. */
            void CheckSortBudget(bool suppress) {
                Next();
                const auto &descriptor = receipt.Descriptor();
                const auto keys = descriptor.layout.capacity;
                const bool sorted = descriptor.sortedTransparency && !suppress;
                auto frame = Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}},
                                                        {.gpu = {.keys = sorted ? keys : 0U, .requireIsolatedTiming = !sorted}}));
                auto builder = Value(RenderGraphBuilder::Create({.maxPasses = 4, .maxResources = 5, .maxUsages = 8, .maxDependencies = 8}));
                auto request = ViewRequest(builder);
                if (sorted) {
                    request.remainingSortKeys = keys - 1;
                    CheckDeniedView(frame, builder, request, keys);
                    request.remainingSortKeys = keys;
                }
                request.suppressDraw = suppress;
                const auto accepted = frame.ScheduleVfxGpu(builder, request);
                REQUIRE(accepted.HasValue());
                CHECK_FALSE(accepted.SortBudgetEvidence());
                CHECK(accepted.Value().dispatched);
                CHECK(accepted.Value().sortKeys == (sorted ? keys : 0U));
                CHECK(accepted.Value().drawCalls == (suppress ? 0U : 1U));
            }

            /** @brief Retry an unsubmitted step in a new frame without minting another logical step. */
            void CheckFrameBudget() {
                const auto keys = receipt.Descriptor().layout.capacity;
                auto frame =
                    Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}}, {.gpu = {.keys = 2 * keys}}));
                auto builder =
                    Value(RenderGraphBuilder::Create({.maxPasses = 8, .maxResources = 8, .maxUsages = 16, .maxDependencies = 16}));
                auto request = ViewRequest(builder);
                request.remainingSortKeys = keys;
                request.remainingResources = 0;
                const auto rejected = RejectWithoutAllocating(frame, builder, request);
                CHECK(rejected.FailureDescriptor() == &RenderGraphExecutionErrors::VfxDrawBudgetExceeded);
                request.remainingResources = 7;
                const auto first = frame.ScheduleVfxGpu(builder, request);
                REQUIRE(first.HasValue());
                CHECK(first.Value().dispatched);
                auto moved = std::move(frame);
                request.view.originDelta.x = 1;
                const auto second = moved.ScheduleVfxGpu(builder, request);
                REQUIRE(second.HasValue());
                CHECK_FALSE(second.Value().dispatched);
                CHECK(second.Value().sortKeys == keys);
                CheckDeniedView(moved, builder, request, 0);
            }

            void CheckSortDuration(bool cold) {
                const auto keys = receipt.Descriptor().layout.capacity;
                audit->Sim()->timing = cold ? VfxGpuSortTiming{true} : VfxGpuSortTiming{true, 600, 1};
                auto frame = Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}},
                                                        {.gpu = {.keys = keys * 2, .requireIsolatedTiming = true, .nanoseconds = 1000}}));
                auto builder =
                    Value(RenderGraphBuilder::Create({.maxPasses = 8, .maxResources = 8, .maxUsages = 16, .maxDependencies = 16}));
                auto request = ViewRequest(builder);
                request.remainingSortKeys = keys;
                const auto first = frame.ScheduleVfxGpu(builder, request);
                REQUIRE(first.HasValue());
                CHECK(first.Value().previousSort.samples == (cold ? 0u : 1u));
                CHECK(first.Value().reservedSortNanoseconds == (cold ? 1000u : 600u));
                request.view.originDelta.x = 1;
                const auto denied = RejectWithoutAllocating(frame, builder, request);
                REQUIRE(denied.SortBudgetEvidence());
                const auto &evidence = *denied.SortBudgetEvidence();
                CHECK(evidence.remainingFrameKeys == keys);
                CHECK(evidence.remainingNanoseconds == (cold ? 0u : 400u));
                CHECK(evidence.requiredNanoseconds == (cold ? 1u : 600u));
            }

            void CheckTimingRequirement() {
                const auto keys = receipt.Descriptor().layout.capacity;
                auto frame = Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}},
                                                        {.gpu = {.keys = keys, .requireIsolatedTiming = true}}));
                auto builder = Value(RenderGraphBuilder::Create({.maxPasses = 4, .maxResources = 5, .maxUsages = 8, .maxDependencies = 8}));
                auto request = ViewRequest(builder);
                request.remainingSortKeys = keys;
                const auto denied = RejectWithoutAllocating(frame, builder, request);
                CHECK(denied.FailureDescriptor() == &RenderGraphExecutionErrors::UnsupportedWorkload);
                CHECK_FALSE(denied.SortBudgetEvidence());
                request.suppressDraw = true;
                REQUIRE(frame.ScheduleVfxGpu(builder, request).HasValue());
            }

            /** @brief Measures expected observation pressure at the real frontend boundary only. */
            void RequiredPressureIsAllocationFree() {
                auto frame = Value(frontend->BeginFrame({.frameNumber = ++frameNumber, .outputExtent = {16, 16}}));
                auto builder =
                    Value(RenderGraphBuilder::Create({.maxPasses = 8, .maxResources = 8, .maxUsages = 16, .maxDependencies = 16}));
                const auto denied = RejectWithoutAllocating(frame, builder, ViewRequest(builder));
                CHECK(denied.FailureDescriptor()->code.Value() == VfxFrameErrors::Pending.code.Value());
                CHECK_FALSE(denied.SortBudgetEvidence());
            }

            std::shared_ptr<Audit> audit{std::make_shared<Audit>()};
            std::unique_ptr<RenderFrontend> frontend;
            Vfx::Tests::GpuSeedFixture seed;
            std::unique_ptr<GpuParticleSimulator> logical;
            VfxGpuPreparationReceipt receipt;

        private:
            VfxGpuGraphRequest ViewRequest(RenderGraphBuilder &builder) const {
                const auto target = Value(builder.ImportTexture(color, RenderGraphResourceClass::Persistent));
                const auto anchor = Value(builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics));
                const auto output = Value(builder.AddPass(RenderPassKind::Graphics, RenderQueueRole::Graphics));
                return Request(target, anchor, output, true);
            }

            static VfxGpuGraphSchedulingOutcome RejectWithoutAllocating(RenderFrameScope &frame, RenderGraphBuilder &builder,
                                                                        const VfxGpuGraphRequest &request) {
                std::size_t allocations{};
                auto denied = [&] {
                    Horo::Tests::AllocationProbe::ScopedMeasurement measurement;
                    auto result = frame.ScheduleVfxGpu(builder, request);
                    allocations = measurement.Snapshot().requests;
                    return result;
                }();
                CHECK(allocations == 0);
                REQUIRE(denied.FailureDescriptor());
                return denied;
            }

            void CheckDeniedView(RenderFrameScope &frame, RenderGraphBuilder &builder, const VfxGpuGraphRequest &request,
                                 std::uint32_t frameKeys) const {
                const auto &descriptor = request.preparation.Descriptor();
                const auto denied = RejectWithoutAllocating(frame, builder, request);
                REQUIRE(denied.FailureDescriptor() == &RenderGraphExecutionErrors::VfxSortBudgetExceeded);
                REQUIRE(denied.SortBudgetEvidence());
                const auto &evidence = *denied.SortBudgetEvidence();
                CHECK(evidence.identity.scene == descriptor.identity.scene);
                CHECK(evidence.identity.activation.slot == descriptor.identity.activation.slot);
                CHECK(evidence.identity.emitter.slot == descriptor.identity.emitter.slot);
                CHECK(evidence.requiredKeys == descriptor.layout.capacity);
                CHECK(evidence.remainingKeys == request.remainingSortKeys);
                CHECK(evidence.frameNumber == frameNumber);
                CHECK(evidence.remainingFrameKeys == frameKeys);
            }

            struct Plan final {
                CompiledRenderGraphExecution graph;
                std::vector<RenderGraphPassWorkload> workloads;
            };

            /** @brief Captures the logical unit lifetime gate explicitly, independent of the cold parent token. */
            VfxGpuGraphRequest Request(RenderGraphResourceId target, RenderGraphPassRef anchor, RenderGraphPassRef output,
                                       bool include) const {
                const auto current = logical->RenderState();
                VfxGpuGraphRequest request{.preparation = receipt,
                                           .generation = current.generation,
                                           .lifetimeCancellation = current.lifetimeCancellation,
                                           .view = {.extent = {16, 16}},
                                           .color = target,
                                           .colorOperations = {.loadOperation = AttachmentLoadOperation::Load},
                                           .lightingComplete = anchor,
                                           .outputTransform = output,
                                           .remainingDrawCalls = 4,
                                           .remainingPasses = 6,
                                           .remainingResources = 7,
                                           .remainingUsages = 15};
                if (include && !logical->PendingWork().empty())
                    request.pending = logical->PendingWork().front();
                return request;
            }

            /** @brief Builds exact imported states and ordered graph workload records without guessed resource mappings. */
            Plan Compile(RenderGraphBuilder &builder, const VfxGpuGraphSchedule &contribution, RenderGraphResourceId color,
                         RenderGraphPassRef anchor, RenderGraphPassRef output) {
                const auto graph = Value(builder.Finalize());
                const auto schedule = Value(CompileRenderGraph(graph));
                std::vector<RenderGraphImportedState> initial{{color, {}, RenderGraphInitialContents::Discarded}};
                initial.insert(initial.end(), contribution.InitialStates().begin(), contribution.InitialStates().end());
                const auto sync = Value(SynthesizeRenderGraphSynchronization(graph, schedule, queues, initial));
                Plan plan{Value(CompileRenderGraphExecution(graph, schedule, sync, queues)), {}};
                for (const auto &pass : plan.graph.Passes()) {
                    if (pass.pass == anchor)
                        plan.workloads.push_back({anchor, RenderGraphColorAttachment{color, {}}});
                    else if (pass.pass == output)
                        plan.workloads.push_back({output, std::monostate{}});
                    else {
                        const auto found = std::ranges::find(contribution.Workloads(), pass.pass, &RenderGraphPassWorkload::pass);
                        REQUIRE(found != contribution.Workloads().end());
                        plan.workloads.push_back(*found);
                    }
                }
                return plan;
            }

            std::vector<RenderQueueAssignment> queues;
            RenderTextureHandle color;
            std::uint64_t frameNumber{};
        };
    }  // namespace

    TEST_CASE("GPU sort keys span all views and reset only with a fresh frame", "[vfx-gpu][frontend][protocol-fake]") {
        Fixture fixture(false, true, Vfx::ParticleSortMode::ByDistance);
        fixture.Next();
        fixture.CheckFrameBudget();
        fixture.CheckFrameBudget();
    }

    TEST_CASE("GPU sorting reserves cold and measured time across views without allocating", "[vfx-gpu][frontend][protocol-fake]") {
        const auto cold = GENERATE(false, true);
        Fixture fixture(false, true, Vfx::ParticleSortMode::ByDistance);
        fixture.Next();
        fixture.CheckSortDuration(cold);
    }

    TEST_CASE("Inline GPU sorting cannot claim isolated hardware timing", "[vfx-gpu][frontend][protocol-fake]") {
        Fixture fixture(false, true, Vfx::ParticleSortMode::ByDistance);
        fixture.Next();
        fixture.CheckTimingRequirement();
    }

    TEST_CASE("GPU view admission charges sorted draws only and preserves denied work for retry", "[vfx-gpu][frontend][protocol-fake]") {
        const auto mode = GENERATE(Vfx::ParticleSortMode::ByDistance, Vfx::ParticleSortMode::None);
        const auto suppress = GENERATE(false, true);
        Fixture fixture(false, true, mode);
        fixture.CheckSortBudget(suppress);
    }

    TEST_CASE("FAKE GPU protocol uses actual issued inventory and abandoned builders do not advance logical ticks",
              "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f;
        const auto sim = f.audit->Sim();
        CHECK(sim->id == f.receipt.Id());
        CHECK(sim->states.size() == VfxGpuStateBufferCount(sim->descriptor));
        CHECK(sim->lease);
        CHECK(sim->RetainedPayloadBytes() >= sizeof(Simulation));
        for (const auto &buffer : sim->states) {
            CHECK(buffer.handle.IsValid());
            CHECK(buffer.instance != 0);
        }
        f.Next();
        CHECK(f.Run(false).scheduled);
        CHECK(f.audit->encodes == 0);
        CHECK(f.Drain().count == 0);
        CHECK(f.logical->RenderState().nextTick == 0);
        REQUIRE(f.Run().presented);
        const auto accepted = f.Drain();
        REQUIRE(accepted.count == 1);
        CHECK(accepted.acknowledgements[0].State() == VfxGpuSubmissionState::Accepted);
        CHECK(f.logical->RenderState().nextTick == 1);
        CHECK(f.logical->ApplyAcknowledgement(accepted.acknowledgements[0]) == GpuParticleStepStatus::StaleAcknowledgement);
        CHECK(f.logical->RenderState().generation == 2);
        sim->Complete();
        const auto completed = f.Drain();
        CHECK(completed.count == 1);
        CHECK(f.logical->RenderState().nextTick == 1);
    }

    TEST_CASE("FAKE GPU protocol rejects mutated work before provider dispatch and retries explicit unsubmitted failures",
              "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f;
        f.Next();
        SECTION("mutated scheduled work") {
            const auto result = f.Run(true, true, true);
            CHECK_FALSE(result.executed);
            CHECK(f.audit->encodes == 0);
        }
        SECTION("provider pre-submit rejection") {
            f.audit->failEncode = true;
            const auto result = f.Run();
            CHECK_FALSE(result.executed);
            CHECK(result.error == "render.test.vfx_protocol_failure");
            const auto rejected = f.Drain();
            REQUIRE(rejected.count == 1);
            CHECK(rejected.acknowledgements[0].State() == VfxGpuSubmissionState::RejectedUnsubmitted);
            CHECK(f.logical->RenderState().nextTick == 0);
            f.audit->failEncode = false;
            f.Next();
        }
        REQUIRE(f.Run().presented);
        CHECK(f.Drain().count == 1);
        CHECK(f.logical->RenderState().nextTick == 1);
    }

    TEST_CASE("FAKE GPU protocol never rewinds accepted or uncertain submissions after frame failure",
              "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f;
        f.Next();
        SECTION("accepted then later presentation failure") {
            f.audit->commit = Commit::AcceptThenFail;
            const auto result = f.Run();
            CHECK(result.executed);
            CHECK_FALSE(result.presented);
            REQUIRE(f.Drain().count == 1);
            CHECK(f.logical->RenderState().nextTick == 1);
            f.audit->Sim()->Emit(VfxGpuSubmissionState::DeviceLost);
            const auto lost = f.Drain();
            REQUIRE(lost.count == 1);
            CHECK(lost.statuses[0] == GpuParticleStepStatus::DeviceLost);
            CHECK(f.logical->RenderState().nextTick == 1);
        }
        SECTION("uncertainty is terminal, not an unsubmitted retry") {
            f.audit->commit = Commit::UncertainThenFail;
            CHECK_FALSE(f.Run().presented);
            const auto uncertain = f.Drain();
            REQUIRE(uncertain.count == 1);
            CHECK(uncertain.statuses[0] == GpuParticleStepStatus::SubmissionUncertain);
            CHECK(f.logical->PrepareStep(0, .25F).status == GpuParticleStepStatus::SubmissionUncertain);
            CHECK_FALSE(f.Run().scheduled);
        }
    }

    TEST_CASE("FAKE scoped completion survives unrelated provider history eviction", "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f;
        f.Next();
        REQUIRE(f.Run().presented);
        REQUIRE(f.Drain().count == 1);
        const auto signal = f.audit->Sim()->signal;
        for (unsigned i = 0; i < 12; ++i)
            f.UnrelatedFrame();
        REQUIRE(std::ranges::find(f.audit->globalHistory, signal) == f.audit->globalHistory.end());
        f.audit->Sim()->Complete();
        const auto completed = f.Drain();
        REQUIRE(completed.count == 1);
        CHECK(completed.acknowledgements[0].State() == VfxGpuSubmissionState::Completed);
        CHECK(completed.acknowledgements[0].Submission() == signal);
        CHECK(completed.statuses[0] == GpuParticleStepStatus::Complete);
    }

    TEST_CASE("FAKE GPU protocol retains required readback quota until the real prepared queue consumer lease retires",
              "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f(true);
        f.Next();
        REQUIRE(f.Run().presented);
        f.Drain();
        const auto step = f.audit->Sim()->step;
        f.audit->Sim()->Complete();
        RenderReadbackResult lease;
        std::array<GpuVfxStepAcknowledgement, 64> facts;
        bool drained{}, processed{};
        RenderReadbackPreparedStatus acquired{};
        std::size_t allocations{};
        {
            Horo::Tests::AllocationProbe::ScopedMeasurement measurement;
            const auto completion = f.frontend->DrainVfxGpuAcknowledgements(facts);
            drained = completion.HasValue();
            if (drained)
                for (std::size_t i = 0; i < completion.Value(); ++i)
                    (void)f.logical->ApplyAcknowledgement(facts[i]);
            processed = f.frontend->ProcessVfxGpuReadbacks().HasValue();
            acquired = f.frontend->AcquireVfxGpuObservation(f.receipt, step, lease);
            allocations = measurement.Snapshot().requests;
        }
        REQUIRE(drained);
        REQUIRE(processed);
        CHECK(allocations == 0);
        REQUIRE(acquired == RenderReadbackPreparedStatus::Complete);
        CHECK(lease.Id().IsValid());
        CHECK(lease.Completion() == f.audit->Sim()->signal);
        f.Next(1);
        f.RequiredPressureIsAllocationFree();
        CHECK(f.audit->copies == 1);
        std::thread consumer([owned = std::move(lease)]() mutable {
            owned = RenderReadbackResult{};
        });
        consumer.join();
        Value(f.frontend->ProcessVfxGpuReadbacks());
        REQUIRE(f.Run().presented);
        f.Drain();
        CHECK(f.audit->Sim()->step.tick == 1);
    }

    TEST_CASE("FAKE GPU readback cancellation retains exact submitted ownership until scoped completion",
              "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f(true);
        f.Next();
        REQUIRE(f.Run().presented);
        REQUIRE(f.Drain().count == 1);
        const auto step = f.audit->Sim()->step;
        REQUIRE(f.frontend->CancelVfxGpuObservation(f.receipt, step) == RenderReadbackPreparedStatus::Complete);
        Value(f.frontend->ProcessVfxGpuReadbacks());
        CHECK(Value(f.frontend->GpuReadbackDiagnostics()).queue.pendingBytes == 2 * VfxGpuObservationWords::Bytes);
        CHECK(f.audit->copies == 0);
        CHECK(f.audit->discards == 0);
        f.audit->Sim()->Complete();
        f.Drain();
        Value(f.frontend->ProcessVfxGpuReadbacks());
        CHECK(f.audit->copies == 0);
        CHECK(f.audit->discards == 1);
        CHECK(Value(f.frontend->GpuReadbackDiagnostics()).queue.pendingBytes == 0);
    }

    TEST_CASE("FAKE GPU protocol cannot weaken captured lifetime or reuse a released receipt", "[vfx-gpu][frontend][protocol-fake]") {
        Fixture f(false, false);
        f.Next();
        REQUIRE(f.Run(false).scheduled);
        SECTION("captured unit lifetime cancels despite absent cold parent") {
            (void)f.logical->Stop();
            CHECK_FALSE(f.Run().scheduled);
        }
        SECTION("explicit frontend release revokes new scheduling") {
            REQUIRE(f.frontend->ReleaseVfxGpuSimulation(f.receipt).HasValue());
            CHECK_FALSE(f.Run().scheduled);
        }
        CHECK(f.audit->encodes == 0);
    }
}  // namespace Horo::Render::ProtocolFake
