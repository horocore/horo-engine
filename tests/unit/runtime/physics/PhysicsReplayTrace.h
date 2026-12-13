#pragma once

#include "Horo/Foundation/Sha256.h"
#include "Horo/Physics/PhysicsWorld.h"

#include <algorithm>
#include <array>
#include <optional>
#include <span>
#include <string_view>

namespace Horo::Physics::StateTest {
    /** @brief First mismatch in canonical tick and stable body order. Zero body denotes a world-level difference. */
    struct ReplayDifference final {
        std::uint64_t tick{};
        PhysicsStateObjectId body{};
        std::string_view property;
    };

    /** @brief Developer trace with explicit caller-chosen history and command bounds. No solver or world pointer is retained. */
    template <std::size_t Ticks, std::size_t Commands> class PhysicsReplayTrace final {
        struct Frame final {
            PhysicsStateSnapshotLease state;
            Sha256Digest digest;
            std::array<PhysicsStructuralCommand, Commands> commands;
            std::size_t count{};
        };

    public:
        /** @brief Retains the exact committed snapshot and by-value commands only after checking the whole frame. */
        [[nodiscard]] Result<void> Record(const PhysicsStateSnapshotLease &state, std::span<const PhysicsStructuralCommand> commands) {
            if (!state.IsValid())
                return Result<void>::Failure(MakeError(PhysicsErrors::InvalidState));
            if (size_ == Ticks || commands.size() > Commands)
                return Result<void>::Failure(MakeError(PhysicsErrors::CapacityExceeded));
            const auto tick = state->World().completedTick;
            if (tick == 0 || state->World().appliedCommands != commands.size() ||
                (size_ && frames_[size_ - 1].state->World().completedTick != tick - 1))
                return Result<void>::Failure(MakeError(PhysicsErrors::CommandOrderInvalid));
            for (std::size_t index = 0; index < commands.size(); ++index) {
                const auto &key = commands[index].order;
                if (ValidatePhysicsCommandOrderKey(key).HasError() || key.simulationTick != tick)
                    return Result<void>::Failure(MakeError(PhysicsErrors::CommandOrderInvalid));
                for (const auto &prior : commands.first(index))
                    if (prior.order.source == key.source && prior.order.sourceSequence == key.sourceSequence)
                        return Result<void>::Failure(MakeError(PhysicsErrors::CommandOrderInvalid));
            }
            auto &frame = frames_[size_];
            frame.state = state;
            frame.digest = ComputeSha256(state->Bytes());
            frame.count = commands.size();
            std::ranges::copy(commands, frame.commands.begin());
            std::ranges::sort(std::span{frame.commands}.first(frame.count), PhysicsCommandOrderLess, &PhysicsStructuralCommand::order);
            ++size_;
            return Result<void>::Success();
        }

        /** @brief Replays through the caller's ordinary fixed-step pipeline and stops at the first differing capture. */
        template <class Advance> [[nodiscard]] std::optional<ReplayDifference> Compare(Advance &&advance) const {
            for (const auto &frame : std::span{frames_}.first(size_)) {
                const auto tick = frame.state->World().completedTick;
                const PhysicsStateSnapshotLease actual = advance(tick, std::span{frame.commands}.first(frame.count));
                if (!actual.IsValid())
                    return ReplayDifference{tick, 0, "capture"};
                if (actual->World().completedTick != tick)
                    return ReplayDifference{tick, 0, "completedTick"};
                if (actual->Compatibility() != frame.state->Compatibility())
                    return ReplayDifference{tick, 0, "compatibility"};
                if (ComputeSha256(actual->Bytes()) != frame.digest)
                    return Locate(tick, *frame.state.Get(), *actual.Get());
            }
            return std::nullopt;
        }

    private:
        /** @brief Compares typed fields, never padding or native identities. */
        static std::string_view BodyProperty(const PhysicsStateBody &a, const PhysicsStateBody &b) noexcept {
            if (a.centerOfMass != b.centerOfMass)
                return "centerOfMass";
            if (a.rotation != b.rotation)
                return "rotation";
            if (a.active != b.active)
                return "active";
            if (a.hasMotion != b.hasMotion)
                return "hasMotion";
            if (a.motion.linearVelocity != b.motion.linearVelocity)
                return "linearVelocity";
            if (a.motion.angularVelocity != b.motion.angularVelocity)
                return "angularVelocity";
            if (a.motion.force != b.motion.force)
                return "force";
            if (a.motion.torque != b.motion.torque)
                return "torque";
            if (a.motion.sleepSpheres != b.motion.sleepSpheres)
                return "sleepSpheres";
            if (a.motion.sleepTimer != b.motion.sleepTimer)
                return "sleepTimer";
            if (a.motion.allowSleeping != b.motion.allowSleeping)
                return "allowSleeping";
            if (a.hasPolicyIntent != b.hasPolicyIntent)
                return "hasPolicyIntent";
            return a.lastLinearIntent != b.lastLinearIntent ? "lastLinearIntent" : "lastAngularIntent";
        }

        static ReplayDifference Locate(std::uint64_t tick, const PhysicsStateSnapshot &expected, const PhysicsStateSnapshot &actual) {
            const auto a = expected.Solver();
            const auto b = actual.Solver();
            for (std::size_t i = 0; i < std::min(a.bodies.size(), b.bodies.size()); ++i) {
                const auto &left = a.bodies[i];
                const auto &right = b.bodies[i];
                if (left.id != right.id)
                    return {tick, std::min(left.id, right.id), "bodyId"};
                if (left != right)
                    return {tick, left.id, BodyProperty(left, right)};
            }
            if (a.bodies.size() != b.bodies.size())
                return {tick, 0, "bodyCount"};
            if (!std::ranges::equal(a.constraints, b.constraints))
                return {tick, 0, "constraints"};
            if (!std::ranges::equal(a.activeBodyOrder, b.activeBodyOrder))
                return {tick, 0, "activeBodyOrder"};
            if (!std::ranges::equal(expected.World().publishedEvents, actual.World().publishedEvents))
                return {tick, 0, "publishedEvents"};
            return {tick, 0, "canonicalBytes"};
        }

        std::array<Frame, Ticks> frames_{};
        std::size_t size_{};
    };
}  // namespace Horo::Physics::StateTest
