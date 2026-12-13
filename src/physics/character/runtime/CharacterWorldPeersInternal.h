#pragma once

/** @file CharacterWorldPeersInternal.h
 * @brief Owner-lane planar capsule pairs from a complete, immutable start-of-tick roster.
 */
#include "CharacterWorldCommandInternal.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace Horo::Character::Detail {
    namespace Peers {
        inline constexpr std::size_t MaximumMembers = 64;
        inline constexpr unsigned MaximumPasses = 8;

        /** @brief A final intent may be absent. Such a member remains a stationary obstacle. */
        struct Member final {
            CharacterPeerBinding binding;
            Math::Vec3 start;
            Physics::PhysicsCapsuleShape capsule;
            float skin{};
            CharacterMovementRequest *command{};
            Math::Vec3 velocity;
            Math::Vec3 travel;
            double fraction{1};
            bool blocked{};
        };

        /** @brief Freeze every pose before solving or invoking a query. No registry pointer survives this call. */
        [[nodiscard]] inline Result<void> Capture(auto &impl, std::span<Member> members, std::span<const CharacterPeerBinding> roster) {
            const auto registryLock = impl.synchronization.LockRegistry();
            if (impl.controllers.Statistics().active != members.size())
                return Result<void>::Failure(MakeError(CharacterErrors::RequestInvalid, "Peer roster must cover all controllers."));
            for (std::size_t i = 0; i < members.size(); ++i) {
                auto &member = members[i];
                member.binding = roster[i];
                const auto duplicate = [&](const Member &prior) {
                    return prior.binding.stableId == member.binding.stableId || prior.binding.controller == member.binding.controller;
                };
                if (member.binding.stableId == 0 || std::ranges::any_of(members.first(i), duplicate))
                    return Result<void>::Failure(MakeError(CharacterErrors::RequestInvalid));
                const auto resolved = impl.controllers.Resolve(member.binding.controller);
                if (resolved.HasError())
                    return Result<void>::Failure(resolved.ErrorValue());
                const auto &record = *resolved.Value();
                if (!record.spawned || record.publication.platformAttached || record.publication.up != Math::Vec3{0, 1, 0} ||
                    record.descriptor.gravity != Math::Vec3{} ||
                    (record.locomotion && record.locomotion->movement.gravityVelocityMetersPerSecond != Math::Vec3{}))
                    return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported));
                member.start = record.publication.position;
                member.capsule = record.capsule;
                member.skin = record.descriptor.skinWidthMeters;
            }
            std::ranges::sort(members, {}, [](const Member &member) {
                return member.binding.stableId;
            });
            return Result<void>::Success();
        }

        /** @brief Pin the final command only, preserving superseded sequences and the original producer payload. */
        [[nodiscard]] inline Result<void> Bind(std::span<Member> members, auto &commands, float seconds, float distanceLimit) {
            for (std::size_t i = 0; i < commands.size(); ++i) {
                if (!IsFinalCommand(commands, i))
                    continue;
                auto &command = commands[i].request;
                auto member = std::ranges::find(members, command.controller, [](const Member &value) {
                    return value.binding.controller;
                });
                if (member == members.end())
                    return Result<void>::Failure(MakeError(CharacterErrors::HandleStale));
                const auto velocity = command.desiredVelocityMetersPerSecond.value_or(Math::Vec3{});
                if (velocity.y != 0 || command.rootMotion || command.jumpRequested || command.detachPlatformRequested ||
                    command.stance != CharacterStanceIntent::Keep || command.shapeChange)
                    return Result<void>::Failure(MakeError(CharacterErrors::OperationUnsupported));
                member->command = &command;
                member->velocity = velocity;
                member->travel = velocity * seconds;
                if (const auto valid = ValidatePlacementDisplacement({}, member->travel, distanceLimit); valid.HasError())
                    return valid;
            }
            return Result<void>::Success();
        }

        /** @brief Earliest incoming root for parallel upright capsules. A negative result denotes initial penetration.
         * The gap between their vertical axis segments is constant throughout the planar sweep.
         */
        [[nodiscard]] inline double Impact(const Member &a, const Member &b, bool includeSkin) noexcept {
            const double x = static_cast<double>(a.start.x) - b.start.x;
            const double z = static_cast<double>(a.start.z) - b.start.z;
            const double gap = std::max(0.0, std::abs(static_cast<double>(a.start.y) - b.start.y) - a.capsule.cylindricalHalfHeightMeters -
                                                 b.capsule.cylindricalHalfHeightMeters);
            const double radius = static_cast<double>(a.capsule.radiusMeters) + b.capsule.radiusMeters;
            const double distanceSquared = x * x + z * z + gap * gap;
            if (distanceSquared < radius * radius)
                return -1;
            const double dx = a.travel.x * a.fraction - b.travel.x * b.fraction;
            const double dz = a.travel.z * a.fraction - b.travel.z * b.fraction;
            const double approach = -(x * dx + z * dz);
            if (approach <= 0)
                return 1;
            const double shell = radius + (includeSkin ? std::min(a.skin, b.skin) : 0.0);
            const double c = distanceSquared - shell * shell;
            if (c <= 0)
                return 0;
            const double discriminant = approach * approach - (dx * dx + dz * dz) * c;
            if (discriminant <= 0)
                return 1;
            // Rationalized smaller root avoids cancellation when the initial gap is tiny.
            return std::min(1.0, c / (approach + std::sqrt(discriminant)));
        }

        /** @brief Hold unresolved pairs and only those followers whose path intersects a newly held start.
         * A member loses its remaining motion at most once. Each new hold needs a check against movers
         * only, so no unordered pair is tested twice here. Unchanged paths already passed the last sweep.
         */
        inline void HoldBlockedChain(std::span<Member> members, std::span<const double> scale) noexcept {
            std::array<std::size_t, MaximumMembers> pending{};
            std::size_t count{};
            const auto moving = [&](std::size_t i) {
                return members[i].fraction > 0 && members[i].travel != Math::Vec3{};
            };
            const auto hold = [&](std::size_t i) {
                members[i].fraction = 0;
                members[i].blocked = true;
                pending[count++] = i;
            };
            for (std::size_t i = 0; i < members.size(); ++i) {
                if (scale[i] < 1 && moving(i))
                    hold(i);
            }
            for (std::size_t next = 0; next < count; ++next) {
                const auto &obstacle = members[pending[next]];
                for (std::size_t i = 0; i < members.size(); ++i) {
                    if (moving(i) && Impact(members[i], obstacle, false) < 1)
                        hold(i);
                }
            }
        }

        /** @brief Each pass reads one immutable set of trajectories, then shortens interacting paths simultaneously. */
        [[nodiscard]] inline Result<void> Solve(std::span<Member> members, bool verifyOnly = false) {
            for (unsigned pass = 0; pass <= MaximumPasses; ++pass) {
                std::array<double, MaximumMembers> scale;
                scale.fill(1);
                bool changed{};
                for (std::size_t i = 0; i < members.size(); ++i) {
                    for (std::size_t j = i + 1; j < members.size(); ++j) {
                        const double fraction = Impact(members[i], members[j], !verifyOnly && pass < MaximumPasses);
                        if (fraction < 0)
                            return Result<void>::Failure(MakeError(CharacterErrors::PlacementInvalid, "Peer capsules already overlap."));
                        if (fraction >= 1)
                            continue;
                        if (verifyOnly)
                            return Result<void>::Failure(MakeError(CharacterErrors::PlacementInvalid, "Unsafe peer trajectory."));
                        changed = true;
                        scale[i] = std::min(scale[i], fraction);
                        scale[j] = std::min(scale[j], fraction);
                    }
                }
                if (!changed)
                    break;
                if (pass == MaximumPasses) {
                    HoldBlockedChain(members, scale);
                    break;
                }
                for (std::size_t i = 0; i < members.size(); ++i) {
                    members[i].fraction *= scale[i];
                    members[i].blocked |= scale[i] < 1;
                }
            }
            return Result<void>::Success();
        }
    }  // namespace Peers

    /** @brief Reuses normal environment sweeps, then rejects any unsafe trajectory before publication. */
    [[nodiscard]] inline Result<std::uint32_t> ResolvePeerFrame(auto &impl, const CharacterFixedTickInput &input,
                                                                CharacterSceneTickAttempt attempt, const CharacterSceneFixedInput &source) {
        using Output = Result<std::uint32_t>;
        if (source.peers.size() > Peers::MaximumMembers)
            return Output::Failure(MakeError(CharacterErrors::CapacityExceeded));
        if (source.teleport || !source.platformTargets.empty() || !source.rootMotion.empty())
            return Output::Failure(MakeError(CharacterErrors::OperationUnsupported));
        std::array<Peers::Member, Peers::MaximumMembers> scratch{};
        auto members = std::span{scratch}.first(source.peers.size());
        if (const auto captured = Peers::Capture(impl, members, source.peers); captured.HasError())
            return Output::Failure(captured.ErrorValue());
        const float seconds = static_cast<float>(input.fixedDelta.ToNanoseconds()) / 1'000'000'000.0F;
        if (const auto bound =
                Peers::Bind(members, impl.fastPath.CommandScratch(), seconds, impl.settings.Values().work.maximumDisplacementMetersPerTick);
            bound.HasError())
            return Output::Failure(bound.ErrorValue());
        if (const auto solved = Peers::Solve(members); solved.HasError())
            return Output::Failure(solved.ErrorValue());
        for (auto &member : members) {
            if (member.command && member.command->desiredVelocityMetersPerSecond)
                member.command->desiredVelocityMetersPerSecond = member.velocity * static_cast<float>(member.fraction);
        }
        const auto resolved = ResolveCommandFrame(impl, input, attempt.attempt);
        for (auto &member : members) {
            if (member.command && member.command->desiredVelocityMetersPerSecond)
                member.command->desiredVelocityMetersPerSecond = member.velocity;
            member.fraction = 1;
            member.travel = {};
        }
        if (resolved.HasError())
            return resolved;
        for (auto &movement : impl.fastPath.MovementResults()) {
            auto member = std::ranges::find(members, movement.controller, [](const Peers::Member &value) {
                return value.binding.controller;
            });
            if (member == members.end() || movement.finalPosition.y != member->start.y || movement.platformAttached)
                return Output::Failure(MakeError(CharacterErrors::OperationUnsupported));
            const auto displacement = movement.finalPosition - member->start;
            const auto velocity = member->velocity;
            const auto pathError =
                std::abs(static_cast<double>(displacement.x) * velocity.z - static_cast<double>(displacement.z) * velocity.x);
            const double tolerance = 0.00001 * std::hypot(static_cast<double>(velocity.x), static_cast<double>(velocity.z));
            if (pathError > tolerance || Math::Dot(displacement, velocity) < 0 ||
                (velocity == Math::Vec3{} && displacement != Math::Vec3{}))
                return Output::Failure(MakeError(CharacterErrors::OperationUnsupported, "Peer motion must stay on the planned segment."));
            member->travel = displacement;
            if (member->blocked)
                movement.collisions = movement.collisions | CharacterCollisionFlags::Sides;
        }
        if (const auto safe = Peers::Solve(members, true); safe.HasError())
            return Output::Failure(safe.ErrorValue());
        return resolved;
    }
}  // namespace Horo::Character::Detail
