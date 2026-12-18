#include "Horo/Destruction/DestructionScenePublication.h"

#include "Horo/Destruction/DestructionErrors.h"

#include <array>
#include <new>
#include <utility>

namespace Horo::Destruction {
    namespace {
        using Output = Result<std::unique_ptr<Runtime::SceneStructuralCandidate>>;
        using Role = DestructionSceneRole;

        bool ValidTicket(const DestructionSceneTicket &ticket) noexcept {
            return ticket.target.IsValid() && ticket.content.IsValid() && ticket.authority.IsValid() && ticket.revision.IsValid() &&
                   ticket.cell.IsValid() && ticket.attempt != 0 && ticket.action <= DestructionSceneAction::Retire &&
                   ticket.profile <= DestructionSceneProfile::Headless;
        }

        bool Matches(const std::unique_ptr<IDestructionSceneReceipt> &receipt, Role role, bool required) noexcept {
            return required ? receipt && receipt->Role() == role : !receipt;
        }

        bool Complete(const DestructionSceneTicket &ticket, const DestructionSceneReceipts &owners) noexcept {
            return Matches(owners.persistence, Role::Persistence, ticket.action == DestructionSceneAction::Retire) &&
                   Matches(owners.physics, Role::Physics, true) &&
                   Matches(owners.render, Role::Render, ticket.profile == DestructionSceneProfile::Rendered) &&
                   Matches(owners.semantics, Role::Semantics, true);
        }

        /** @brief Keeps every root private until Scene accepts the entire group, including other Scene participants. */
        class Publication final : public Runtime::SceneStructuralCandidate {
        public:
            Publication(const DestructionSceneTicket &ticket, DestructionSceneReceipts owners, CancellationToken cancellation)
                : ticket_(ticket), owners_(std::move(owners)), cancellation_(std::move(cancellation)) {}

            Result<void> ValidatePublication() const override {
                if (phase_ == Phase::Published || phase_ == Phase::Notified)
                    return Result<void>::Failure(MakeError(DestructionErrors::StateTerminal));
                phase_ = Phase::Prepared;
                for (const auto *owner : OrderedOwners()) {
                    if (!owner)
                        continue;
                    if (owner->Ticket() != ticket_)
                        return Result<void>::Failure(MakeError(DestructionErrors::StaleGeneration));
                    if (auto result = owner->ValidatePublication(); result.HasError())
                        return result;
                }
                if (cancellation_.IsCancellationRequested())
                    return Result<void>::Failure(MakeError(DestructionErrors::CancelledBeforeCommit));
                phase_ = Phase::Validated;
                return Result<void>::Success();
            }

            void Publish() noexcept override {
                if (phase_ != Phase::Validated)
                    return;
                phase_ = Phase::Published;
                for (auto *owner : OrderedOwners())
                    if (owner)
                        owner->Publish();
            }

            Result<void> AfterPublication() override {
                if (phase_ != Phase::Published)
                    return Result<void>::Failure(MakeError(DestructionErrors::StateInvalid));
                phase_ = Phase::Notified;
                auto first = Result<void>::Success();
                for (auto *owner : OrderedOwners()) {
                    if (!owner)
                        continue;
                    auto result = owner->AfterPublication();
                    if (result.HasError() && first.HasValue())
                        first = std::move(result);
                }
                return first;
            }

        private:
            /** @brief Durable transfer precedes removal. The semantic switch always follows body and visibility transfers. */
            [[nodiscard]] auto OrderedOwners() const noexcept -> std::array<IDestructionSceneReceipt *, 4> {
                return {owners_.persistence.get(), owners_.physics.get(), owners_.render.get(), owners_.semantics.get()};
            }

            DestructionSceneTicket ticket_;
            DestructionSceneReceipts owners_;
            CancellationToken cancellation_;
            enum class Phase : std::uint8_t {
                Prepared,
                Validated,
                Published,
                Notified
            };
            mutable Phase phase_{Phase::Prepared};
        };
    }  // namespace

    /** @copydoc PrepareDestructionScenePublication */
    Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> PrepareDestructionScenePublication(const DestructionSceneTicket &ticket,
                                                                                                  DestructionSceneReceipts receipts,
                                                                                                  CancellationToken cancellation) {
        if (cancellation.IsCancellationRequested())
            return Output::Failure(MakeError(DestructionErrors::CancelledBeforeCommit));
        if (!ValidTicket(ticket))
            return Output::Failure(MakeError(DestructionErrors::IdentityInvalid));
        if (!Complete(ticket, receipts))
            return Output::Failure(MakeError(DestructionErrors::CompositionInvalid));
        try {
            return Output::Success(std::make_unique<Publication>(ticket, std::move(receipts), std::move(cancellation)));
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(DestructionErrors::LimitExceeded));
        }
    }
}  // namespace Horo::Destruction
