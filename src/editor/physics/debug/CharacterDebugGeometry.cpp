#include "CharacterDebugGeometry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace Horo::Editor {
    namespace {
        using Character::CharacterDebugProbePurpose;
        using Character::CharacterDebugSnapshot;
        using Math::Vec3;

        constexpr std::array<Vec3, 3> Axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};

        /** @brief Match both stable ownership and exact publication, including same-tick replacement. */
        [[nodiscard]] bool Matches(const Character::CharacterDebugSnapshotIdentity &actual,
                                   const Character::CharacterDebugSnapshotIdentity &expected) noexcept {
            return actual.controller == expected.controller && actual.physicsWorld == expected.physicsWorld &&
                   actual.collisionFilterGeneration == expected.collisionFilterGeneration &&
                   actual.originGeneration == expected.originGeneration &&
                   actual.physicsSnapshotRevision == expected.physicsSnapshotRevision &&
                   actual.observationTick == expected.observationTick && actual.sourceTick == expected.sourceTick &&
                   actual.ageTicks == expected.ageTicks && actual.worldPublicationRevision == expected.worldPublicationRevision &&
                   actual.controllerStateRevision == expected.controllerStateRevision &&
                   actual.transformPublicationRevision == expected.transformPublicationRevision;
        }

        /** @brief Count full pairs even after the caller's prefix fills. Never publish invalid endpoints. */
        struct Lines final {
            std::span<Vec3> storage;
            std::size_t required{};
            bool invalid{};

            void Add(Vec3 start, Vec3 end) noexcept {
                if (!Math::IsFinite(start) || !Math::IsFinite(end)) {
                    invalid = true;
                    return;
                }
                if (required + 2 <= storage.size()) {
                    storage[required] = start;
                    storage[required + 1] = end;
                }
                required += 2;
            }
        };

        /** @brief Draw a circle or outward semicircle on the same sixteen-segment angular grid. */
        void Arc(Lines &lines, Vec3 center, Vec3 first, Vec3 second, bool semicircle) noexcept {
            const int count = semicircle ? 8 : 16;
            auto previous = center + first;
            for (int i = 1; i < count; ++i) {
                const float angle = std::numbers::pi_v<float> * static_cast<float>(i) / 8.0F;
                const auto point = center + first * std::cos(angle) + second * std::sin(angle);
                lines.Add(previous, point);
                previous = point;
            }
            lines.Add(previous, semicircle ? center - first : center + first);
        }

        /** @brief Draw the cylindrical span and hemispheres around the publication's own up axis. */
        void Capsule(Lines &lines, Vec3 position, Vec3 up, const Physics::PhysicsCapsuleShape &shape) noexcept {
            const auto reference = std::abs(up.y) < 0.9F ? Axes[1] : Axes[0];
            const auto right = Math::Normalize(Math::Cross(up, reference));
            const auto forward = Math::Normalize(Math::Cross(right, up));
            const auto offset = up * shape.cylindricalHalfHeightMeters;
            const auto top = position + offset;
            const auto bottom = position - offset;
            const auto x = right * shape.radiusMeters;
            const auto z = forward * shape.radiusMeters;
            Arc(lines, top, x, z, false);
            if (top != bottom)
                Arc(lines, bottom, x, z, false);
            for (const auto axis : {x, z}) {
                if (top != bottom) {
                    lines.Add(bottom + axis, top + axis);
                    lines.Add(bottom - axis, top - axis);
                }
                Arc(lines, top, axis, up * shape.radiusMeters, true);
                Arc(lines, bottom, axis, up * -shape.radiusMeters, true);
            }
        }

        [[nodiscard]] CharacterDebugLayer ProbeLayer(CharacterDebugProbePurpose purpose) noexcept {
            if (purpose == CharacterDebugProbePurpose::Ground)
                return CharacterDebugLayer::GroundProbes;
            if (purpose == CharacterDebugProbePurpose::Step)
                return CharacterDebugLayer::Step;
            return CharacterDebugLayer::Probes;
        }

        /** @brief Draw only observed casts and overlap volumes, without reconstructing a hypothetical trajectory. */
        void Probes(Lines &lines, const CharacterDebugSnapshot &snapshot, CharacterDebugLayer layer,
                    CharacterDebugGeometry &output) noexcept {
            const auto availability = snapshot.ProbeAvailability();
            output.evidenceLimited = snapshot.OmittedProbes() != 0 ||
                                     availability == Character::CharacterDebugProbeAvailability::CapacityLimited ||
                                     availability == Character::CharacterDebugProbeAvailability::StorageUnavailable;
            for (const auto &probe : snapshot.Probes()) {
                if (ProbeLayer(probe.purpose) != layer)
                    continue;
                output.evidenceLimited |= probe.inventoryTruncated;
                if (probe.kind == Character::CharacterDebugProbeKind::Overlap)
                    Capsule(lines, probe.position, probe.up, probe.capsule);
                else
                    lines.Add(probe.position, probe.position + probe.direction * probe.distanceMeters);
            }
        }

        /** @brief Read copied contact, slope and attachment facts without resolving Physics handles. */
        void Movement(Lines &lines, const CharacterDebugSnapshot &snapshot, CharacterDebugLayer layer,
                      CharacterDebugGeometry &output) noexcept {
            if (!snapshot.Locomotion())
                return;
            const auto &movement = snapshot.Locomotion()->movement;
            const float size = snapshot.Capsule().radiusMeters;
            if (layer == CharacterDebugLayer::Contacts || layer == CharacterDebugLayer::Normals) {
                output.evidenceLimited = movement.truncated || snapshot.OmittedContacts() != 0;
                for (const auto &contact : std::span{movement.contacts}.first(movement.contactCount)) {
                    if (layer == CharacterDebugLayer::Normals) {
                        lines.Add(contact.point, contact.point + contact.normal * size);
                    } else {
                        for (const auto axis : Axes) {
                            const auto marker = axis * (size * 0.1F);
                            lines.Add(contact.point - marker, contact.point + marker);
                        }
                    }
                }
            } else if (layer == CharacterDebugLayer::Slope) {
                output.sliding = movement.sliding;
                if (!movement.grounded)
                    return;
                output.slopeDegrees = movement.groundSlopeDegrees;
                lines.Add(movement.groundPoint, movement.groundPoint + movement.groundNormal * size);
                if (movement.groundNormal != movement.up)
                    lines.Add(movement.groundPoint, movement.groundPoint + movement.up * size);
            } else if (layer == CharacterDebugLayer::Platform && movement.platformAttachment) {
                const auto &pose = movement.platformAttachment->sampledBodyPose;
                for (const auto axis : Axes)
                    lines.Add(pose.translation, pose.translation + pose.rotation.Rotate(axis) * size);
            }
        }
    }  // namespace

    /** @copydoc BuildCharacterDebugGeometry */
    CharacterDebugGeometry BuildCharacterDebugGeometry(const CharacterDebugGeometryRequest &request, std::span<Vec3> storage) noexcept {
        if (request.layer > CharacterDebugLayer::Platform)
            return {.status = CharacterDebugGeometryStatus::Invalid};
        if (!request.snapshot)
            return {};
        const auto &snapshot = *request.snapshot;
        if (!Matches(snapshot.Identity(), request.expected) || snapshot.Identity().ageTicks > request.maximumAgeTicks)
            return {.status = CharacterDebugGeometryStatus::Stale};

        Lines lines{storage};
        CharacterDebugGeometry result;
        switch (request.layer) {
            case CharacterDebugLayer::Capsule:
                Capsule(lines, snapshot.Transform().position, snapshot.Transform().up, snapshot.Capsule());
                break;
            case CharacterDebugLayer::Step:
                if (snapshot.Locomotion()) {
                    const auto flags = snapshot.Locomotion()->movement.collisions;
                    result.stepApplied = (flags | Character::CharacterCollisionFlags::Step) == flags;
                }
                [[fallthrough]];
            case CharacterDebugLayer::Probes:
            case CharacterDebugLayer::GroundProbes:
                Probes(lines, snapshot, request.layer, result);
                break;
            case CharacterDebugLayer::Contacts:
            case CharacterDebugLayer::Normals:
            case CharacterDebugLayer::Slope:
            case CharacterDebugLayer::Platform:
                Movement(lines, snapshot, request.layer, result);
                break;
        }
        if (lines.invalid)
            return {.status = CharacterDebugGeometryStatus::Invalid};
        if (lines.required != 0)
            result.status = CharacterDebugGeometryStatus::Ready;
        result.requiredVertexCount = lines.required;
        result.outputTruncated = lines.required > storage.size();
        result.positions = storage.first(std::min(lines.required, storage.size() - storage.size() % 2));
        return result;
    }
}  // namespace Horo::Editor
