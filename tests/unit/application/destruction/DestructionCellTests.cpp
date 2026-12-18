#include "DestructionSaveFixture.h"
#include "Horo/Destruction/DestructionCell.h"
#include "PhysicsTestUtils.h"
#include "RenderFrontendTestSupport.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Destruction {
    namespace {
        using namespace SaveTest;
        namespace WS = WorldStreaming;
        namespace Rendering = Tests::RenderFrontendTesting;

        DestructionSceneTicket ActivationTicket() {
            std::array<std::uint8_t, 16> guid{};
            guid.back() = 1;
            return {.target = Binding().target,
                    .content = Content(),
                    .authority = Id<DestructionAuthorityEpoch>(1),
                    .revision = Id<DestructionStateRevision>(2),
                    .cell = {WS::WorldPartitionId::Create(guid).Value(),
                             Id<WS::PartitionEpoch>(1),
                             {0, 0, 0, 0, WS::StreamingLayerId::Create(0).Value()},
                             Id<WS::StreamingGeneration>(1)},
                    .attempt = 1};
        }

        class Handoff final : public IDestructionSceneReceipt {
        public:
            Handoff(DestructionSceneTicket ticket, bool &durable, bool ready = true) : ticket_(ticket), durable_(durable), ready_(ready) {
                ticket_.action = DestructionSceneAction::Retire;
                ++ticket_.attempt;
            }

            const DestructionSceneTicket &Ticket() const noexcept override {
                return ticket_;
            }

            DestructionSceneRole Role() const noexcept override {
                return DestructionSceneRole::Persistence;
            }

            Result<void> ValidatePublication() const override {
                if (!ready_)
                    return Result<void>::Failure(MakeError(DestructionErrors::CompositionInvalid));
                return Result<void>::Success();
            }

            void Publish() noexcept override {
                durable_ = true;
            }

            Result<void> AfterPublication() override {
                return Result<void>::Success();
            }

        private:
            DestructionSceneTicket ticket_;
            bool &durable_;
            bool ready_;
        };

#if HORO_TEST_PHYSICS_NATIVE
        struct Fixture final {
            std::unique_ptr<Physics::PhysicsRuntime> runtime =
                Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Canonical).Value();
            std::unique_ptr<Physics::PhysicsWorld> world = runtime->PrepareWorld(Physics::Test::SmallWorldSettings()).Value();
            std::shared_ptr<Render::RenderFrontend> frontend = Rendering::CreateTrackingFrontend();
            std::array<Physics::PhysicsSceneGroupShape, 1> shapes{
                Physics::PhysicsSceneGroupShape{Physics::PhysicsShapeDescriptor{Physics::PhysicsBoxShape{}}}};
            std::array<DestructionChunkRequest, 2> chunks{};
            CancellationSource cancellation;
            DestructionCellInput input{.ticket = ActivationTicket(),
                                       .shapes = shapes,
                                       .chunks = chunks,
                                       .renderer = frontend,
                                       .cancellation = cancellation.Token()};

            std::shared_ptr<WS::StreamingCellStateLedger> ledger;

            WS::StreamingCellOperation Progress(std::uint64_t id, WS::StreamingCellOperationKind kind,
                                                std::initializer_list<WS::StreamingCellOperationTransition> states) {
                auto operation =
                    WS::StreamingCellOperation::Create({Id<WS::StreamingCellOperationId>(id), input.ticket.cell}, kind).Value();
                for (auto transition : states) {
                    operation = operation.Advance(operation.Handle(), transition).Value();
                    if (transition != WS::StreamingCellOperationTransition::Admit || kind != WS::StreamingCellOperationKind::Retire)
                        REQUIRE(ledger->Apply(ledger->Owner(), operation).HasValue());
                }
                return operation;
            }

            void Mount() {
                using enum WS::StreamingCellOperationTransition;
                Progress(10, WS::StreamingCellOperationKind::Load, {Admit, BeginPreparation, Complete});
                Progress(11, WS::StreamingCellOperationKind::Activate, {Admit, BeginPreparation, BeginActivation, Complete});
            }

            WS::StreamingCellOperation Evict() {
                using enum WS::StreamingCellOperationTransition;
                return Progress(12, WS::StreamingCellOperationKind::Retire, {Admit, BeginRetirement});
            }

            Fixture() {
                const auto &fence = input.ticket.cell;
                const WS::StreamingRuntimeOwnerToken owner{fence.partition, fence.epoch, Id<WS::StreamingRuntimeOwnerId>(7)};
                ledger = std::make_shared<WS::StreamingCellStateLedger>(WS::StreamingCellStateLedger::Create({owner, 4}).Value());
                input.residency = ledger;
                Mount();
                REQUIRE(world->Activate(Physics::PhysicsWorldId::Create(701).Value()).HasValue());
                Physics::PhysicsBodyDescriptor intact;
                intact.shape = world->CreateSceneShape(Physics::PhysicsBoxShape{}).Value();
                input.intact = world->CreateSceneBody({intact}).Value();
                const auto buffers = Rendering::QueueTriangleBuffers(*frontend);
                REQUIRE(frontend->ProcessResourceRequests().HasValue());
                const auto mesh = [&] {
                    auto descriptor = Rendering::MeshDescriptor(buffers.vertex.handle, buffers.index.handle);
                    return std::make_shared<const Render::RenderMeshHandle>(frontend->CreateMesh(descriptor).Value().handle);
                };
                input.intactMesh = mesh();
                for (std::size_t i = 0; i < chunks.size(); ++i) {
                    chunks[i].id = Id<DestructionChunkId>(i + 1);
                    chunks[i].mesh = mesh();
                    auto &body = chunks[i].body.descriptor.body;
                    body.motion = Physics::PhysicsMotionType::Dynamic;
                    body.pose.translation.x = static_cast<float>(i) * 3;
                    body.mass = Physics::PhysicsMass{1};
                }
                REQUIRE(frontend->ProcessResourceRequests().HasValue());
            }

            void Counts(std::uint32_t intact, std::uint32_t active) const {
                const auto observed = world->ReadSceneActivation().Value();
                CHECK(observed.staticBodies == intact);
                CHECK(observed.awakeMovingBodies == active);
            }

            DestructionCell Activate() {
                auto prepared = PrepareDestructionCell(*world, input).Value();
                auto &cell = prepared.cell;
                const auto initial = cell.Read(input.ticket);
                REQUIRE(initial);
                CHECK(initial->intactMesh == input.intactMesh);
                CHECK(initial->chunks.empty());
                REQUIRE(prepared.candidate->ValidatePublication().HasValue());
                Counts(1, 0);
                prepared.candidate->Publish();
                REQUIRE(prepared.candidate->AfterPublication().HasValue());
                Counts(0, 2);
                return std::move(cell);
            }
        };
#endif
    }  // namespace

    TEST_CASE("Cell admission rejects empty recipes and cancelled work before native preparation", "[destruction][cell]") {
        auto runtime = Physics::PhysicsRuntime::Create(Physics::PhysicsRuntimeMode::Null).Value();
        auto world = runtime->PrepareWorld(Physics::Test::SmallWorldSettings()).Value();
        CancellationSource cancellation;
        DestructionCellInput input{.ticket = ActivationTicket(), .cancellation = cancellation.Token()};
        Physics::Test::RequireError(PrepareDestructionCell(*world, input), DestructionErrors::LimitExceeded);
        cancellation.RequestCancellation();
        Physics::Test::RequireError(PrepareDestructionCell(*world, input), DestructionErrors::CancelledBeforeCommit);
    }

#if HORO_TEST_PHYSICS_NATIVE
    TEST_CASE("Native chunk activation and retirement switch visibility and body ownership together", "[destruction][cell][native]") {
        Fixture f;
        auto cell = f.Activate();
        const auto snapshot = cell.Read(f.input.ticket);
        REQUIRE(snapshot);
        CHECK_FALSE(snapshot->intactMesh);
        REQUIRE(snapshot->chunks.size() == 2);
        for (std::size_t i = 0; i < snapshot->chunks.size(); ++i) {
            const auto &chunk = snapshot->chunks[i];
            CHECK(chunk.mesh == f.chunks[i].mesh);
            CHECK(chunk.id == f.chunks[i].id);
            CHECK(f.world->ReadSceneBodyReconciliation(chunk.body).HasValue());
        }
        bool durable{};
        CHECK(cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(f.input.ticket, durable)).HasError());
        f.Evict();
        auto stale = f.input.ticket;
        stale.cell.generation = Id<WS::StreamingGeneration>(2);
        CHECK_FALSE(cell.Read(stale));
        CHECK(cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(stale, durable)).HasError());
        auto retire = cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(f.input.ticket, durable)).Value();
        REQUIRE(retire->ValidatePublication().HasValue());
        CHECK_FALSE(durable);
        CHECK(cell.Read(f.input.ticket) == snapshot);
        retire->Publish();
        CHECK(durable);
        CHECK_FALSE(cell.Read(f.input.ticket));
        f.Counts(0, 0);
        retire.reset();
        for (const auto &chunk : snapshot->chunks)
            CHECK(f.world->ReadSceneBodyReconciliation(chunk.body).HasError());
        CHECK(cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(f.input.ticket, durable)).HasError());
    }

    TEST_CASE("Aborted native chunk preparation leaves the original body and intact mesh", "[destruction][cell][rollback]") {
        Fixture f;
        auto staged = PrepareDestructionCell(*f.world, f.input).Value();
        REQUIRE(staged.candidate->ValidatePublication().HasValue());
        SECTION("Cancellation") {
            f.cancellation.RequestCancellation();
        }
        SECTION("One render resource disappeared") {
            REQUIRE(f.frontend->ReleaseMesh(*f.chunks.back().mesh).HasValue());
        }
        REQUIRE(staged.candidate->ValidatePublication().HasError());
        staged.candidate->Publish();
        staged.candidate.reset();
        f.Counts(1, 0);
        REQUIRE(f.world->ReadSceneBodyReconciliation(f.input.intact).HasValue());
        CHECK(staged.cell.Read(f.input.ticket)->intactMesh == f.input.intactMesh);
        CHECK(f.world->PrepareSceneGroup({}, {}).HasValue());
    }

    TEST_CASE("Rejected durable handoff keeps the active cell eligible for retirement", "[destruction][cell][rollback]") {
        Fixture f;
        auto cell = f.Activate();
        bool durable{};
        f.Evict();
        auto retire = cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(f.input.ticket, durable, false)).Value();
        REQUIRE(retire->ValidatePublication().HasError());
        retire->Publish();
        retire.reset();
        CHECK_FALSE(durable);
        f.Counts(0, 2);
        REQUIRE(cell.Read(f.input.ticket));
        CHECK(cell.Read(f.input.ticket)->chunks.size() == 2);
        CHECK(cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(f.input.ticket, durable)).HasError());
        auto retry = f.input.ticket;
        ++retry.attempt;
        REQUIRE(cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(retry, durable)).HasValue());
    }

    TEST_CASE("A prepared fracture cannot cross replacement or shutdown", "[destruction][cell][native]") {
        Fixture f;
        auto staged = PrepareDestructionCell(*f.world, f.input).Value();
        REQUIRE(staged.candidate->ValidatePublication().HasValue());
        SECTION("Owner shutdown") {
            REQUIRE(f.ledger->BeginShutdown(f.ledger->Owner()).HasValue());
        }
        SECTION("Unmounted authority") {
            f.ledger.reset();
        }
        SECTION("Replacement generation") {
            const auto retirement = f.Evict();
            const auto ack = retirement.Advance(retirement.Handle(), WS::StreamingCellOperationTransition::AcknowledgeRetirement).Value();
            REQUIRE(f.ledger->Apply(f.ledger->Owner(), ack).HasValue());
            f.input.ticket.cell.generation = Id<WS::StreamingGeneration>(2);
            f.Mount();
        }
        REQUIRE(staged.candidate->ValidatePublication().HasError());
        staged.candidate->Publish();
        staged.candidate.reset();
        CHECK_FALSE(staged.cell.Read(ActivationTicket()));
        f.Counts(1, 0);
    }

    TEST_CASE("Headless chunks own bodies without visibility resources", "[destruction][cell][native]") {
        Fixture f;
        f.input.ticket.profile = DestructionSceneProfile::Headless;
        CHECK(PrepareDestructionCell(*f.world, f.input).HasError());
        f.input.renderer.reset();
        f.input.intactMesh.reset();
        for (auto &chunk : f.chunks)
            chunk.mesh.reset();
        auto active = f.Activate();
        REQUIRE(active.Read(f.input.ticket));
        CHECK_FALSE(active.Read(f.input.ticket)->chunks.front().mesh);
    }

    TEST_CASE("An abandoned Scene owner cannot commit a native fracture", "[destruction][cell][native]") {
        Fixture f;
        auto candidate = PrepareDestructionCell(*f.world, f.input).Value().candidate;
        CHECK(candidate->ValidatePublication().HasError());
        candidate->Publish();
        candidate.reset();
        f.Counts(1, 0);
    }

    TEST_CASE("Native cell validation rejects malformed chunk recipes without spending solver capacity", "[destruction][cell]") {
        Fixture f;
        SECTION("Duplicate chunk identity") {
            f.chunks.back().id = f.chunks.front().id;
        }
        SECTION("Missing mesh") {
            f.chunks.back().mesh.reset();
        }
        SECTION("Missing shape") {
            f.chunks.back().body.shape = 1;
        }
        SECTION("Invalid second body") {
            f.chunks.back().body.descriptor.body.mass = Physics::PhysicsMass{-1};
        }
        SECTION("Mixing private and resident shape identities") {
            f.chunks.back().body.descriptor.body.shape = f.world->CreateSceneShape(Physics::PhysicsBoxShape{}).Value();
        }
        CHECK(PrepareDestructionCell(*f.world, f.input).HasError());
        f.Counts(1, 0);
        CHECK(f.world->PrepareSceneGroup({}, {}).HasValue());
    }

    TEST_CASE("Chunk retirement releases unreferenced roots and respects other bodies and mesh readers", "[destruction][cell][native]") {
        Fixture f;
        f.input.shapes = {};
        const auto shape = f.world->CreateSceneShape(Physics::PhysicsBoxShape{}).Value();
        Physics::PhysicsSceneBodyDescriptor replacement;
        replacement.body.shape = shape;
        bool shared{};
        SECTION("Last two users belong to the same cell") {}
        SECTION("An unrelated body retains the root") {
            REQUIRE(f.world->CreateSceneBody(replacement).HasValue());
            shared = true;
        }
        for (auto &chunk : f.chunks)
            chunk.body.descriptor.body.shape = shape;
        auto staged = PrepareDestructionCell(*f.world, f.input).Value();
        REQUIRE(staged.candidate->ValidatePublication().HasValue());
        staged.candidate->Publish();
        staged.candidate.reset();
        auto &cell = staged.cell;
        auto reader = cell.Read(f.input.ticket);
        std::weak_ptr<const Render::RenderMeshHandle> lease = f.chunks.front().mesh;
        f.chunks.front().mesh.reset();
        f.Evict();
        bool durable{};
        auto retire = cell.PrepareRetirement(*f.world, std::make_unique<Handoff>(f.input.ticket, durable)).Value();
        REQUIRE(retire->ValidatePublication().HasValue());
        retire->Publish();
        retire.reset();
        REQUIRE(durable);
        CHECK_FALSE(lease.expired());
        reader.reset();
        CHECK(lease.expired());
        const auto created = f.world->CreateSceneBody(replacement);
        if (shared)
            CHECK(created.HasValue());
        else
            Physics::Test::RequireError(created, Physics::PhysicsErrors::HandleStale);
    }
#endif
}  // namespace Horo::Destruction
