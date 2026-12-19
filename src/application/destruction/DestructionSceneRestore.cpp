#include "Horo/Destruction/DestructionSceneRestore.h"

#include "Horo/Destruction/DestructionErrors.h"

#include <new>
#include <utility>

namespace Horo::Destruction {
    namespace {
        using Output = Result<PreparedDestructionSceneRestore>;

        bool MatchesDestination(const DestructionSceneTicket &ticket, const CanonicalDestructionSnapshot &state) noexcept {
            return ticket.target == state.target && ticket.content == state.content && ticket.authority == state.authority &&
                   ticket.revision == state.revision;
        }
    }  // namespace

    /** @brief Final Scene participant, transferring the preallocated root only after all representations commit. */
    class DestructionRestoreReceipt final : public IDestructionSceneReceipt {
    public:
        DestructionRestoreReceipt(const DestructionSceneTicket &ticket, DecodedDestructionSaveState state,
                                  std::shared_ptr<DestructionRestoreRoot> root, const IDestructionRestorePhysics &physics)
            : ticket_(ticket), pending_(std::make_unique<const DecodedDestructionSaveState>(std::move(state))), root_(std::move(root)),
              physics_(physics) {}

        const DestructionSceneTicket &Ticket() const noexcept override {
            return ticket_;
        }

        DestructionSceneRole Role() const noexcept override {
            return DestructionSceneRole::Semantics;
        }

        Result<void> ValidatePublication() const override {
            if (!pending_ || root_->Published())
                return Result<void>::Failure(MakeError(DestructionErrors::StateTerminal));
            const auto *motion = physics_.Motion();
            if (pending_->physics.has_value() != (motion != nullptr) || (motion && *pending_->physics != *motion))
                return Result<void>::Failure(MakeError(DestructionErrors::StaleGeneration));
            return Result<void>::Success();
        }

        void Publish() noexcept override {
            root_->published_ = std::move(pending_);
        }

        Result<void> AfterPublication() override {
            return Result<void>::Success();
        }

    private:
        DestructionSceneTicket ticket_;
        std::unique_ptr<const DecodedDestructionSaveState> pending_;
        std::shared_ptr<DestructionRestoreRoot> root_;
        const IDestructionRestorePhysics &physics_;  // Sibling owned by the same aggregate until after semantic destruction.
    };

    /** @copydoc PrepareDestructionSceneRestore */
    Result<PreparedDestructionSceneRestore> PrepareDestructionSceneRestore(const DestructionSceneTicket &ticket,
                                                                           Runtime::CanonicalValueReader source,
                                                                           DestructionRestoreInput input,
                                                                           std::unique_ptr<IDestructionRestorePhysics> physics,
                                                                           std::unique_ptr<IDestructionSceneReceipt> render,
                                                                           const DestructionCanonicalLimits &limits) {
        if (!physics || input.preparedPhysics || ticket.action != DestructionSceneAction::Activate)
            return Output::Failure(MakeError(DestructionErrors::CompositionInvalid));
        input.preparedPhysics = physics->Motion();
        auto decoded = PrepareDestructionRestore(std::move(source), input, limits);
        if (decoded.HasError())
            return Output::Failure(std::move(decoded).ErrorValue());
        if (!MatchesDestination(ticket, decoded.Value().state))
            return Output::Failure(MakeError(DestructionErrors::StaleGeneration));
        try {
            auto root = std::make_shared<DestructionRestoreRoot>();
            auto semantics = std::make_unique<DestructionRestoreReceipt>(ticket, std::move(decoded).Value(), root, *physics);
            DestructionSceneReceipts owners{.physics = std::move(physics), .render = std::move(render), .semantics = std::move(semantics)};
            auto candidate = PrepareDestructionScenePublication(ticket, std::move(owners), input.expected.fence.cancellation);
            if (candidate.HasError())
                return Output::Failure(std::move(candidate).ErrorValue());
            return Output::Success(PreparedDestructionSceneRestore{std::move(candidate).Value(), std::move(root)});
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(DestructionErrors::LimitExceeded));
        }
    }
}  // namespace Horo::Destruction
