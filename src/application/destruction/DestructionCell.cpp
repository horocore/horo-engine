#include "Horo/Destruction/DestructionCell.h"

#include "Horo/Destruction/DestructionErrors.h"
#include "Horo/Runtime/Render/RenderFrontend.h"

#include <algorithm>
#include <array>
#include <new>
#include <utility>

namespace Horo::Destruction {
    using SceneCandidate = Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>;
    namespace WS = WorldStreaming;
    using CellResult = Result<PreparedDestructionCell>;

    struct DestructionCell::State final {
        DestructionSceneTicket ticket;
        std::shared_ptr<const DestructionCellView> current;
        std::vector<Physics::ShapeHandle> shapes;
        std::weak_ptr<const WS::StreamingCellStateLedger> residency;
        WS::StreamingRuntimeOwnerToken owner;
        std::uint64_t lastAttempt{};

        [[nodiscard]] bool Admits(DestructionSceneAction action) const noexcept {
            const auto ledger = residency.lock();
            if (!ledger || ledger->Owner() != owner)
                return false;
            const bool activate = action == DestructionSceneAction::Activate;
            if (activate && ledger->Lifecycle() != WS::StreamingCellStateLedgerLifecycle::Active)
                return false;
            const auto required = activate ? WS::StreamingCellState::Active : WS::StreamingCellState::Evicting;
            return std::ranges::any_of(ledger->Records(), [&](const auto &row) {
                return row.operation.fence == ticket.cell && row.state == required;
            });
        }
    };

    namespace {
        using NativeGroup = std::unique_ptr<Physics::PhysicsSceneBodyPreparation>;

        bool ValidMesh(const DestructionMeshLease &mesh, bool rendered) noexcept {
            return rendered ? mesh && mesh->IsValid() : !mesh;
        }

        bool ValidShape(const Physics::PhysicsSceneGroupBody &body, std::size_t count, Physics::PhysicsWorldId world) noexcept {
            const auto resident = body.descriptor.body.shape;
            if (count == 0)
                return body.shape == 0 && resident.IsValid() && resident.world == world;
            return !resident.IsValid() && body.shape < count;
        }

        /** @brief A recipe uses either owned private shapes or immutable bindings already admitted by Physics. */
        Result<NativeGroup> PrepareBodies(Physics::PhysicsWorld &world, const DestructionCellInput &input) {
            if (input.shapes.empty()) {
                std::vector<Physics::PhysicsSceneBodyDescriptor> descriptors;
                descriptors.reserve(input.chunks.size());
                for (const auto &chunk : input.chunks)
                    descriptors.push_back(chunk.body.descriptor);
                return world.PrepareSceneBodies(descriptors);
            }
            std::vector<Physics::PhysicsSceneGroupBody> bodies;
            bodies.reserve(input.chunks.size());
            for (const auto &chunk : input.chunks)
                bodies.push_back(chunk.body);
            return world.PrepareSceneGroup(input.shapes, bodies);
        }

        Result<void> ValidateInput(const DestructionCellInput &input, const Physics::PhysicsWorld &world) {
            if (input.cancellation.IsCancellationRequested())
                return Result<void>::Failure(MakeError(DestructionErrors::CancelledBeforeCommit));
            if (input.chunks.empty() || input.chunks.size() > 256 || input.shapes.size() > 1024)
                return Result<void>::Failure(MakeError(DestructionErrors::LimitExceeded));
            const bool rendered = input.ticket.profile == DestructionSceneProfile::Rendered;
            if (input.ticket.action != DestructionSceneAction::Activate || input.intact.world != world.Identity() ||
                rendered != static_cast<bool>(input.renderer) || !ValidMesh(input.intactMesh, rendered))
                return Result<void>::Failure(MakeError(DestructionErrors::CompositionInvalid));
            DestructionChunkId previous;
            for (const auto &chunk : input.chunks) {
                if (!chunk.id.IsValid() || chunk.id <= previous || !ValidMesh(chunk.mesh, rendered) ||
                    chunk.body.descriptor.body.motion != Physics::PhysicsMotionType::Dynamic ||
                    !ValidShape(chunk.body, input.shapes.size(), world.Identity()))
                    return Result<void>::Failure(MakeError(DestructionErrors::DescriptorInvalid));
                previous = chunk.id;
            }
            return Result<void>::Success();
        }

        /** @brief The allocation-free commit transfers a reserved group before the Scene view changes. */
        class BodyReceipt final : public IDestructionSceneReceipt {
        public:
            BodyReceipt(const DestructionSceneTicket &ticket, NativeGroup group) : ticket_(ticket), group_(std::move(group)) {}

            const DestructionSceneTicket &Ticket() const noexcept override {
                return ticket_;
            }

            DestructionSceneRole Role() const noexcept override {
                return DestructionSceneRole::Physics;
            }

            Result<void> ValidatePublication() const override {
                return group_->ValidatePublication();
            }

            void Publish() noexcept override {
                group_->Publish();
            }

            Result<void> AfterPublication() override {
                return Result<void>::Success();
            }

        private:
            DestructionSceneTicket ticket_;
            NativeGroup group_;
        };

        /** @brief Pin checked rendering dependencies until the visibility snapshot is transferred. */
        class MeshReceipt final : public IDestructionSceneReceipt {
        public:
            MeshReceipt(const DestructionSceneTicket &ticket, std::shared_ptr<const Render::RenderFrontend> renderer,
                        std::shared_ptr<const DestructionCellView> next)
                : ticket_(ticket), renderer_(std::move(renderer)), next_(std::move(next)) {}

            const DestructionSceneTicket &Ticket() const noexcept override {
                return ticket_;
            }

            DestructionSceneRole Role() const noexcept override {
                return DestructionSceneRole::Render;
            }

            Result<void> ValidatePublication() const override {
                if (!next_)
                    return Result<void>::Success();
                for (const auto &chunk : next_->chunks) {
                    auto state = renderer_->ResourceState(*chunk.mesh);
                    if (state.HasError())
                        return Result<void>::Failure(std::move(state).ErrorValue());
                    if (state.Value() != Render::RenderResourceState::Ready)
                        return Result<void>::Failure(MakeError(DestructionErrors::CompositionInvalid));
                }
                return Result<void>::Success();
            }

            void Publish() noexcept override {}  // Visibility and body bindings share the final semantic root.

            Result<void> AfterPublication() override {
                return Result<void>::Success();
            }

        private:
            DestructionSceneTicket ticket_;
            std::shared_ptr<const Render::RenderFrontend> renderer_;
            std::shared_ptr<const DestructionCellView> next_;
        };
    }  // namespace

    /** @brief Retain the former view through commit. Releasing mesh leases cannot reenter the commit gate. */
    class DestructionCellTransaction final : public IDestructionSceneReceipt {
        using State = DestructionCell::State;
        using View = std::shared_ptr<const DestructionCellView>;

    public:
        DestructionCellTransaction(const DestructionSceneTicket &ticket, std::shared_ptr<State> state, View next)
            : ticket_(ticket), state_(std::move(state)), previous_(state_->current), next_(std::move(next)) {}

        const DestructionSceneTicket &Ticket() const noexcept override {
            return ticket_;
        }

        DestructionSceneRole Role() const noexcept override {
            return DestructionSceneRole::Semantics;
        }

        Result<void> ValidatePublication() const override {
            // On the serialized owner lane the activation receipt must never be its own last owner.
            if (state_->current != previous_ || !state_->Admits(ticket_.action) ||
                (ticket_.action == DestructionSceneAction::Activate && state_.use_count() == 1))
                return Result<void>::Failure(MakeError(DestructionErrors::StaleGeneration));
            return Result<void>::Success();
        }

        void Publish() noexcept override {
            state_->current = std::move(next_);
        }

        Result<void> AfterPublication() override {
            return Result<void>::Success();
        }

        static CellResult Prepare(Physics::PhysicsWorld &world, const DestructionCellInput &input) {
            auto state = std::make_shared<State>();
            state->ticket = input.ticket;
            state->lastAttempt = input.ticket.attempt;
            const auto ledger = input.residency.lock();
            if (!ledger)
                return CellResult::Failure(MakeError(DestructionErrors::StaleGeneration));
            state->residency = ledger;
            state->owner = ledger->Owner();
            if (!state->Admits(input.ticket.action))
                return CellResult::Failure(MakeError(DestructionErrors::StaleGeneration));
            auto prepared = PrepareBodies(world, input);
            if (prepared.HasError())
                return CellResult::Failure(std::move(prepared).ErrorValue());
            auto group = std::move(prepared).Value();
            if (auto retire = group->PrepareRetirement(std::array{input.intact}, {}, {}); retire.HasError())
                return CellResult::Failure(std::move(retire).ErrorValue());
            state->current = std::make_shared<DestructionCellView>(DestructionCellView{input.intact, input.intactMesh, {}});
            state->shapes.assign(group->Shapes().begin(), group->Shapes().end());
            auto next = std::make_shared<DestructionCellView>();
            next->chunks.reserve(input.chunks.size());
            for (const auto &chunk : input.chunks)
                next->chunks.push_back({chunk.id, group->Handles()[next->chunks.size()], chunk.mesh});
            DestructionSceneReceipts owners;
            owners.physics = std::make_unique<BodyReceipt>(input.ticket, std::move(group));
            if (input.renderer)
                owners.render = std::make_unique<MeshReceipt>(input.ticket, input.renderer, next);
            owners.semantics = std::make_unique<DestructionCellTransaction>(input.ticket, state, std::move(next));
            auto candidate = PrepareDestructionScenePublication(input.ticket, std::move(owners), input.cancellation);
            if (candidate.HasError())
                return CellResult::Failure(std::move(candidate).ErrorValue());
            return CellResult::Success(PreparedDestructionCell{DestructionCell(std::move(state)), std::move(candidate).Value()});
        }

    private:
        DestructionSceneTicket ticket_;
        std::shared_ptr<State> state_;
        View previous_;
        View next_;
    };

    DestructionCell::DestructionCell(std::shared_ptr<State> state) : state_(std::move(state)) {}

    /** @copydoc DestructionCell::Read */
    std::shared_ptr<const DestructionCellView> DestructionCell::Read(const DestructionSceneTicket &ticket) const noexcept {
        if (!state_ || state_->ticket != ticket || !state_->current)
            return nullptr;
        return state_->Admits(DestructionSceneAction::Activate) || state_->Admits(DestructionSceneAction::Retire) ? state_->current
                                                                                                                  : nullptr;
    }

    /** @copydoc DestructionCell::PrepareRetirement */
    SceneCandidate DestructionCell::PrepareRetirement(Physics::PhysicsWorld &world, std::unique_ptr<IDestructionSceneReceipt> handoff,
                                                      CancellationToken cancellation) const {
        if (cancellation.IsCancellationRequested())
            return SceneCandidate::Failure(MakeError(DestructionErrors::CancelledBeforeCommit));
        if (!state_ || !state_->current || state_->current->chunks.empty() || !handoff)
            return SceneCandidate::Failure(MakeError(DestructionErrors::StateInvalid));
        auto ticket = state_->ticket;
        ticket.action = DestructionSceneAction::Retire;
        if (!state_->Admits(ticket.action) || handoff->Ticket().attempt <= state_->lastAttempt)
            return SceneCandidate::Failure(MakeError(DestructionErrors::StaleGeneration));
        ticket.attempt = handoff->Ticket().attempt;
        if (handoff->Ticket() != ticket)
            return SceneCandidate::Failure(MakeError(DestructionErrors::StaleGeneration));
        try {
            std::vector<Physics::BodyHandle> bodies;
            bodies.reserve(state_->current->chunks.size());
            for (const auto &chunk : state_->current->chunks)
                bodies.push_back(chunk.body);
            auto prepared = world.PrepareSceneGroup({}, {});
            if (prepared.HasError())
                return SceneCandidate::Failure(std::move(prepared).ErrorValue());
            auto group = std::move(prepared).Value();
            if (auto removed = group->PrepareRetirement(bodies, state_->shapes, {}); removed.HasError())
                return SceneCandidate::Failure(std::move(removed).ErrorValue());
            DestructionSceneReceipts owners;
            owners.persistence = std::move(handoff);
            owners.physics = std::make_unique<BodyReceipt>(ticket, std::move(group));
            if (ticket.profile == DestructionSceneProfile::Rendered)
                owners.render = std::make_unique<MeshReceipt>(ticket, nullptr, nullptr);
            owners.semantics = std::make_unique<DestructionCellTransaction>(ticket, state_, nullptr);
            auto preparedScene = PrepareDestructionScenePublication(ticket, std::move(owners), std::move(cancellation));
            if (preparedScene.HasValue())
                state_->lastAttempt = ticket.attempt;
            return preparedScene;
        } catch (const std::bad_alloc &) {
            return SceneCandidate::Failure(MakeError(DestructionErrors::LimitExceeded));
        }
    }

    /** @copydoc PrepareDestructionCell */
    CellResult PrepareDestructionCell(Physics::PhysicsWorld &world, const DestructionCellInput &input) {
        if (auto valid = ValidateInput(input, world); valid.HasError())
            return CellResult::Failure(std::move(valid).ErrorValue());
        try {
            return DestructionCellTransaction::Prepare(world, input);
        } catch (const std::bad_alloc &) {
            return CellResult::Failure(MakeError(DestructionErrors::LimitExceeded));
        }
    }
}  // namespace Horo::Destruction
