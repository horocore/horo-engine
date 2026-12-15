#pragma once

/** @file CharacterReplayTestHelpers.h
 * @brief Bounded tick evidence for the two-controller free-motion fixture. No checkpoint or restore authority.
 */
#include "CharacterWorldTestHelpers.h"
#include "Horo/Foundation/Sha256.h"
#include "internal/CharacterSceneFixedAccess.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <concepts>
#include <span>

namespace Horo::Character::ReplayTest {
    /** @brief Fixture IDs are stable across different live world generations and slot assignments. */
    inline constexpr std::array<std::uint64_t, 2> Controllers{17, 41};
    using Velocities = std::array<float, Controllers.size()>;
    using Tape = std::array<std::optional<Velocities>, 4>;
    inline constexpr Tape Commands{Velocities{3, -6}, std::nullopt, Velocities{2, 4}, Velocities{-2, 5}};

    /** @brief Source tick and sequence remain unchanged on an explicitly empty frame. */
    struct Evidence final {
        std::uint64_t tick{}, controller{}, sourceTick{}, sequence{}, stateRevision{};
        CharacterStance stance{};
        std::array<float, 3> position{};
        std::array<float, 7> basis{};
        std::array<float, 6> velocities{};
    };

    using Trace = std::array<Evidence, Commands.size() * Controllers.size()>;

    /** @brief Quaternion signs describe the same rotation. Prefer a positive first nonzero component in w,x,y,z order. */
    inline std::array<float, 7> CanonicalBasis(Math::Vec3 up, Math::Quaternion q) {
        const std::array components{q.w, q.x, q.y, q.z};
        const auto first = std::ranges::find_if(components, [](float value) {
            return value != 0.F;
        });
        REQUIRE(first != components.end());
        const float sign = *first < 0.F ? -1.F : 1.F;
        return {up.x, up.y, up.z, sign * q.w, sign * q.x, sign * q.y, sign * q.z};
    }

    /** @brief Read only committed free-motion fields. The fixture has no supports, root packets or moving platforms. */
    inline Evidence Capture(const CharacterWorld &world, CharacterControllerHandle handle, std::uint64_t controller) {
        const auto snapshot = world.ControllerLocomotionSnapshot(handle).Value();
        REQUIRE(ValidateCharacterLocomotionSnapshot(snapshot, world.ControllerDescriptor(handle).Value()).HasValue());
        const auto &movement = snapshot.movement;
        REQUIRE_FALSE(movement.grounded);
        REQUIRE_FALSE(movement.sliding);
        REQUIRE_FALSE(movement.rootMotion);
        const auto position = movement.finalPosition;
        const auto up = movement.up;
        const auto q = movement.finalHeading;
        const auto achieved = movement.achievedVelocityMetersPerSecond;
        const auto gravity = movement.gravityVelocityMetersPerSecond;
        return {world.PublishedTick().completedTick,
                controller,
                snapshot.tick,
                movement.sequence,
                snapshot.stateRevision,
                snapshot.stance,
                {position.x, position.y, position.z},
                CanonicalBasis(up, q),
                {achieved.x, achieved.y, achieved.z, gravity.x, gravity.y, gravity.z}};
    }

    /** @brief Explicit little-endian words avoid padding, native endianness and container metadata. */
    inline bool Append(Sha256Builder &builder, std::unsigned_integral auto word) {
        std::array<std::byte, sizeof(word)> bytes{};
        for (std::size_t index{}; index < bytes.size(); ++index)
            bytes[index] = static_cast<std::byte>((word >> (8 * index)) & 0xffU);
        return builder.Update(bytes);
    }

    /** @brief Fixed-schema output digest, domain-separated from ADR-092 resumable state hashes. */
    inline Sha256Digest Digest(const Evidence &sample) {
        static constexpr char Domain[] = "HORO.CHARACTER.TEST.FREE_MOTION.V1";
        Sha256Builder hash;
        bool valid = hash.Update(std::as_bytes(std::span{Domain}));
        for (const auto word : {sample.tick, sample.controller, sample.sourceTick, sample.sequence, sample.stateRevision})
            valid = valid && Append(hash, word);
        valid = valid && Append(hash, static_cast<std::uint8_t>(sample.stance));
        const auto appendComponents = [&](const auto &components) {
            for (float value : components)
                valid = valid && std::isfinite(value) && Append(hash, std::bit_cast<std::uint32_t>(value == 0.F ? 0.F : value));
        };
        appendComponents(sample.position);
        appendComponents(sample.basis);
        appendComponents(sample.velocities);
        REQUIRE(valid);
        return hash.Finalize();
    }

    /** @brief ADR-092 drift limits annotate an exact mismatch and cannot turn it into a match. */
    inline bool WithinTolerance(const Evidence &a, const Evidence &b) {
        const auto near = [](const auto &left, const auto &right, double absolute) {
            return std::ranges::equal(left, right, [absolute](double x, double y) {
                return std::abs(x - y) <= std::max(absolute, 1.0e-6 * std::max(std::abs(x), std::abs(y)));
            });
        };
        return a.tick == b.tick && a.controller == b.controller && a.sourceTick == b.sourceTick && a.sequence == b.sequence &&
               a.stateRevision == b.stateRevision && a.stance == b.stance && near(a.position, b.position, 1.0e-4) &&
               near(a.basis, b.basis, 1.0e-6) && near(a.velocities, b.velocities, 1.0e-5);
    }

    struct Divergence final {
        std::uint64_t tick{}, controller{}, sourceTick{}, sequence{};
        Sha256Digest expected, actual;
        bool withinTolerance{};
    };

    /** @brief Both traces have exactly one sample per tick and authored controller, in that order. */
    inline std::optional<Divergence> FirstDivergence(const Trace &reference, const Trace &replay) {
        for (std::size_t index{}; index < reference.size(); ++index) {
            const auto &before = reference[index];
            const auto &after = replay[index];
            const auto expected = Digest(before);
            const auto actual = Digest(after);
            if (expected != actual)
                return Divergence{before.tick,
                                  before.controller,
                                  before.sourceTick,
                                  before.sequence,
                                  expected,
                                  actual,
                                  WithinTolerance(before, after)};
        }
        return {};
    }

    enum class Source {
        Live,
        Journal
    };

    /** @brief Bind the same authored tape to fresh live handles and replay through each owner's own journal. */
    inline Trace Run(const Tape &tape, Source source) {
        using Access = Detail::CharacterSceneFixedAccess;
        auto active = TestDetail::ActiveWorldWithControllers(2);
        auto &world = *active.world;
        const bool replay = source == Source::Journal;
        if (replay)
            std::ranges::reverse(active.controllers);
        TestDetail::OverlapProbe placement;
        for (const auto handle : active.controllers)
            REQUIRE(world.SpawnController(handle, placement.Context(world.Descriptor())).HasValue());
        Trace trace;
        auto history = replay ? Access::PrepareJournal(world, Commands.size(), trace.size()).Value() : nullptr;
        std::size_t written{};
        std::uint64_t sequence{};
        for (std::size_t index{}; index < tape.size(); ++index) {
            const auto tick = index + 1;
            const auto delta = TestDetail::FixedTick(tick).fixedDelta;
            std::array<CharacterMovementRequest, Controllers.size()> frame{};
            if (tape[index]) {
                ++sequence;
                for (std::size_t id{}; id < Controllers.size(); ++id) {
                    frame[id] = TestDetail::Movement(active.controllers[id], tick, sequence);
                    frame[id].desiredVelocityMetersPerSecond = Math::Vec3{(*tape[index])[id], 0, 0};
                }
            }
            const auto commands = std::span{frame}.first(tape[index] ? frame.size() : 0);
            if (replay) {
                REQUIRE(Access::Record(world, *history, tick, delta, commands).HasValue());
            } else {
                for (const auto &command : commands)
                    REQUIRE(world.QueueMovementCommand(command).HasValue());
            }
            const Detail::CharacterSceneTickAttempt attempt{tick, tick};
            REQUIRE(Access::Stage(world, attempt, {.delta = delta, .history = history.get()}).HasValue());
            Access::Commit(world, attempt);
            REQUIRE(world.PublishedTick().completedTick == tick);
            for (std::size_t id{}; id < Controllers.size(); ++id)
                trace[written++] = Capture(world, active.controllers[id], Controllers[id]);
        }
        return trace;
    }
}  // namespace Horo::Character::ReplayTest
