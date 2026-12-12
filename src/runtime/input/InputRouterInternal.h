#pragma once
#include "Horo/Runtime/InputCollection.h"
#include "InputAccessibilityRouter.h"
#include "InputCollectionInternal.h"

#include <algorithm>
#include <bitset>

namespace Horo::Input {
    /** @brief Fixed exact transition ledger avoids frame-hot hash-node allocation and identity collisions. */
    struct GamepadTransitions {
        struct Entry {
            GamepadDeviceId device;
            BindingControlKind kind;
            std::uint64_t control;
            bool operator==(const Entry &) const noexcept = default;
        };

        std::array<Entry, MaximumConsumedGamepadTransitions> entries{};
        std::size_t count{};
        bool capacityExceeded{};

        bool Consume(const Entry &entry) noexcept {
            if (const auto used = std::span(entries).first(count); std::ranges::find(used, entry) != used.end())
                return false;
            if (count == entries.size()) {
                capacityExceeded = true;
                return false;
            }
            entries[count++] = entry;
            return true;
        }

        void clear() noexcept {
            count = 0;
            capacityExceeded = false;
        }
    };

    /** @brief Checks generation and raw control shape independently of ordering and input values. */
    [[nodiscard]] inline bool SameGamepadLayout(const RawInputSnapshot &snapshot, std::span<const GamepadState> baselines) noexcept {
        return snapshot.gamepads.size() == baselines.size() && std::ranges::all_of(snapshot.gamepads, [&](const GamepadState &pad) {
            const auto baseline = std::ranges::find(baselines, pad.id, &GamepadState::id);
            return baseline != baselines.end() && baseline->rawAxes.size() == pad.rawAxes.size() &&
                   baseline->rawButtons.size() == pad.rawButtons.size();
        });
    }

    struct InputRouter::Impl {
        /** @brief Shares physical edges and consumption while fencing player latches across keyboard transfers. */
        struct ContextModifiers {
            StickyModifierLatch aggregate;
            StickyModifierLatch assigned;

            /** @brief Feeds the same snapshot to both readers. @param physical Current physical modifiers. */
            void Observe(const ModifierState physical) noexcept {
                aggregate.Observe(physical);
                assigned.Observe(physical);
            }

            /** @brief Consumes each sequential chord once across both read paths. */
            void Consume() noexcept {
                aggregate.Consume();
                assigned.Consume();
            }

            /** @brief Clears both latches on a shared context or device boundary. */
            void Reset() noexcept {
                aggregate.Reset();
                assigned.Reset();
            }
        };

        struct Context {
            std::uint64_t token;
            InputContextId id;
            InputContextKind kind;
            InputContextPropagation propagation{InputContextPropagation::Exclusive};
            ContextModifiers sticky;
            std::uint64_t bindingContinuity{1}; /**< Non-reusable generation of uninterrupted rebinding eligibility. */
        };

        /** @brief Returns zero when the captured context is missing or its continuity counter was exhausted. */
        [[nodiscard]] std::uint64_t BindingContinuity(const std::uint64_t token) const noexcept {
            const auto found = std::ranges::find(contexts, token, &Context::token);
            return found == contexts.end() ? 0 : found->bindingContinuity;
        }

        struct Capture {
            std::uint64_t token;
            std::uint64_t context;
            PointerButton button;
            IInputCaptureOwner *owner;
        };

        /** @brief Inspection may share eligibility, but mouse delivery remains exclusive to an existing capture owner. */
        [[nodiscard]] bool MayRoutePointer(const std::uint64_t context) const noexcept {
            return !capture || capture->context == context;
        }

        // One owner and one delivery window govern all committed text and pre-edit state.
        struct TextFocusState {
            std::uint64_t focusToken{0};
            std::uint64_t minimumCompositionRevision{0};
            std::uint64_t lastDeliveredCompositionRevision{0};
            bool served{false};
            bool blockedFrame{false};
        };

        std::shared_ptr<InputCollectionLifetime> collection;
        const RawInputSnapshot *snapshot{nullptr};
        const RawInputSnapshot *previousSnapshot{nullptr};
        RawInputSnapshot empty;
        std::vector<Context> contexts;
        std::optional<Capture> capture;
        std::vector<ActionDescriptor> actions;
        InputBindingProfile profile;
        std::vector<Detail::AccessibilityActionIdentity> accessibilityActions;
        Detail::InputAccessibilityRouter accessibility;
        /** @brief Tests actual owner eligibility; publication-only routing suspension is optional for lifecycle cancellation. */
        [[nodiscard]] bool ContextEligible(std::uint64_t token, bool requireRouting = true) const noexcept;
        /** @brief Cancels preempted/focus-lost contexts before any replacement action can be read. */
        void CancelIneligibleAccessibility() noexcept;
        /** @brief Latches interruptions even when the owner polls only a later, fully recovered frame. */
        void ObserveCaptureContinuity(bool focusLost, bool resetModifiers) noexcept;

        /** @brief Frame-local admission ledger shared by direct reads and action evaluation/rollback. */
        struct ConsumptionState final {
            std::bitset<static_cast<std::size_t>(Key::Count)> keys;
            std::bitset<static_cast<std::size_t>(PointerButton::Count)> pointerButtons;
            std::bitset<static_cast<std::size_t>(SensorAxis::Count)> gyroTransitions;
            std::bitset<MaximumTouchContacts> touchContacts;
            bool pointerMotion{};
            GamepadTransitions gamepadTransitions;
            bool wheelX{false};
            bool wheelY{false};
        };

        ConsumptionState consumed;
        InputDeviceAssignments assignments;
        // Exact pre-disconnect owners survive current-assignment pruning for one release frame.
        std::array<std::optional<GamepadDeviceId>, 256> previousPlayerDevices{};
        std::optional<PlayerId> keyboardMousePlayer{0};
        std::uint64_t configurationRevision{1};
        std::uint64_t assignmentRevision{1};
        ActionReadStatus lastActionStatus{ActionReadStatus::Unavailable};
        std::uint64_t nextToken{1};
        bool modalBarrier{false};
        bool blockNextFrame{false};
        bool bindingCaptureTerminal{false};
        TextFocusState textFocus;
        // Last explicit ownership change per player. Unrelated transfers do not invalidate pending commands.
        std::array<std::uint64_t, 256> playerAssignmentRevisions{};
        /** @brief Advances the shared routing revision and records both ends of a device transfer. */
        void RecordAssignmentChange(std::optional<PlayerId> previous, std::optional<PlayerId> next) noexcept;
    };

}  // namespace Horo::Input
