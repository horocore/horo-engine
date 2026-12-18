#include "../../state/envelope/PhysicsStateWireInternal.h"
#include "Horo/Physics/CharacterState.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <new>
#include <tuple>

namespace Horo::Character {
    namespace {
        using Physics::StateDetail::Wire;
        using Bytes = std::span<const std::byte>;
        using Encoded = Result<std::vector<std::byte>>;
        using Decoded = Result<CanonicalCharacterStateV1>;
        constexpr std::uint32_t Magic = 0x52484348;  // HCHR
        constexpr std::uint32_t Schema = 1;
        constexpr std::size_t HeaderBytes = 164;
        constexpr std::size_t DigestBytes = 32;
        constexpr std::size_t PrefixBytes = HeaderBytes + 2 * DigestBytes;
        constexpr std::uint32_t BaseBytes = 174;
        constexpr std::uint32_t GroundBytes = 57;
        constexpr std::uint32_t PlatformBytes = 81;
        constexpr std::uint32_t MaximumControllers = 65536;
        constexpr char ControllerDomain[] = "HORO.CHARACTER.STATE.CONTROLLER.V1";
        constexpr char WorldDomain[] = "HORO.CHARACTER.STATE.WORLD.V1";

        struct Header {
            std::uint32_t magic{Magic};
            std::uint32_t schema{Schema};
            CharacterCheckpointHeaderV1 value;
            std::uint32_t count{};
        };

        void Coordinate(Wire &wire, Math::WorldCoordinate64 &position) {
            auto axes = position.Millimeters();
            for (auto &axis : axes) {
                auto bits = std::bit_cast<std::uint64_t>(axis);
                wire.Integer(bits);
                axis = std::bit_cast<std::int64_t>(bits);
            }
            position = Math::WorldCoordinate64::FromMillimeters(axes[0], axes[1], axes[2]);
        }

        void HeaderFields(Wire &wire, Header &header) {
            auto &cut = header.value;
            wire.Integer(header.magic);
            wire.Integer(header.schema);
            wire.Integer(cut.semanticVersion);
            wire.Integer(cut.commandProtocol);
            wire.Integer(cut.committedTick);
            wire.Integer(cut.sceneRevision);
            wire.Integer(cut.structuralRevision);
            wire.Integer(cut.worldIdentity);
            wire.Integer(cut.originRevision);
            Coordinate(wire, cut.origin);
            wire.Integer(cut.collisionSchema);
            wire.Integer(cut.profileRevision);
            for (auto &byte : cut.physicsCheckpoint.bytes)
                wire.Integer(byte);
            for (auto &byte : cut.determinismFingerprint.bytes)
                wire.Integer(byte);
            wire.Integer(header.count);
        }

        bool ValidCut(const CharacterCheckpointHeaderV1 &cut) {
            return cut.semanticVersion == 1 && cut.commandProtocol == 1 && cut.sceneRevision && cut.structuralRevision &&
                   cut.worldIdentity && cut.originRevision && cut.collisionSchema && cut.profileRevision &&
                   cut.physicsCheckpoint != Sha256Digest{} && cut.determinismFingerprint != Sha256Digest{};
        }

        bool Scalar(Wire &wire, float &value) {
            if (value == 0)
                value = 0.0F;
            wire.Float(value);
            return std::isfinite(value) && (value != 0 || !std::signbit(value));
        }

        bool Vector(Wire &wire, Math::Vec3 &value) {
            return Scalar(wire, value.x) && Scalar(wire, value.y) && Scalar(wire, value.z);
        }

        bool Unit(Wire &wire, Math::Vec3 &value) {
            return Vector(wire, value) && std::abs(value.x * value.x + value.y * value.y + value.z * value.z - 1.0F) <= 1e-5F;
        }

        bool Rotation(Wire &wire, Math::Quaternion &q) {
            const auto negative = [&] {
                return std::tuple{q.w, q.x, q.y, q.z} < std::tuple{0.F, 0.F, 0.F, 0.F};
            };
            if (negative())
                q = {-q.x, -q.y, -q.z, -q.w};
            if (!Scalar(wire, q.x) || !Scalar(wire, q.y) || !Scalar(wire, q.z) || !Scalar(wire, q.w) || negative())
                return false;
            return std::abs(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z - 1.0F) <= 1e-5F;
        }

        template <class Enum> void Enumeration(Wire &wire, Enum &value) {
            auto raw = static_cast<std::underlying_type_t<Enum>>(value);
            wire.Integer(raw);
            value = static_cast<Enum>(raw);
        }

        template <class T> bool Present(Wire &wire, std::optional<T> &item) {
            bool present = item.has_value();
            wire.Boolean(present);
            if (present && !item)
                item.emplace();
            return present;
        }

        bool Support(Wire &wire, CharacterGroundState &ground) {
            auto &id = ground.binding;
            wire.Integer(id.body);
            wire.Integer(id.shape);
            wire.Integer(id.child);
            auto surface = id.surface.Bytes();
            for (auto &byte : surface)
                wire.Integer(byte);
            id.surface = Physics::SurfaceMaterialId::FromBytes(surface);
            if (!id.shape || !Unit(wire, ground.normal) || !Scalar(wire, ground.distance) || ground.distance < 0)
                return false;
            if (!Present(wire, ground.platform))
                return true;
            auto &base = *ground.platform;
            Enumeration(wire, base.motion);
            return id.body && (base.motion <= Physics::PhysicsMotionType::Dynamic) && Vector(wire, base.localContact) &&
                   Unit(wire, base.localNormal) && Vector(wire, base.localRoot.translation) && Rotation(wire, base.localRoot.rotation) &&
                   Vector(wire, base.sampledPose.translation) && Rotation(wire, base.sampledPose.rotation);
        }

        bool ControllerFields(Wire &wire, CharacterControllerStateV1 &row) {
            auto &binding = row.binding;
            wire.Integer(binding.object);
            wire.Integer(binding.component);
            wire.Integer(binding.descriptorRevision);
            wire.Integer(binding.interactionRevision);
            wire.Integer(row.sourceTick);
            wire.Integer(row.revision);
            wire.Integer(row.movementRevision);
            wire.Integer(row.sequence);
            wire.Integer(row.movementSequence);
            wire.Integer(row.teleportTick);
            wire.Integer(row.rootMotion.simulationTick);
            wire.Integer(row.rootMotion.attempt);
            if (!Vector(wire, row.position) || !Rotation(wire, row.heading) || !Unit(wire, row.up) || !Vector(wire, row.velocity) ||
                !Vector(wire, row.gravityVelocity))
                return false;
            Enumeration(wire, row.stance);
            Enumeration(wire, row.collisions);
            wire.Boolean(row.sliding);
            wire.Boolean(row.revalidateGround);
            if (!Scalar(wire, row.customRadius) || !Scalar(wire, row.customHalfHeight))
                return false;
            return !Present(wire, row.ground) || Support(wire, *row.ground);
        }

        bool ValidContinuation(const CharacterControllerStateV1 &row) {
            if (!row.movementSequence)
                return !row.ground && !row.sliding && row.velocity == Math::Vec3{} && row.gravityVelocity == Math::Vec3{} &&
                       row.collisions == CharacterCollisionFlags::None && (!row.sourceTick || row.teleportTick == row.sourceTick);
            if (!row.sourceTick || !row.movementRevision || row.movementRevision >= row.revision)
                return false;
            if (!row.ground)
                return true;
            const auto flags = static_cast<std::uint16_t>(row.collisions);
            return !row.sliding && (flags & static_cast<std::uint16_t>(CharacterCollisionFlags::Ground)) != 0 &&
                   Math::Dot(row.ground->normal, row.up) > 0;
        }

        bool ValidRow(const CharacterControllerStateV1 &row, std::uint64_t tick, const CharacterStateBinding &previous) {
            const auto &id = row.binding;
            if (!id.object || !id.component || !id.descriptorRevision || !id.interactionRevision ||
                std::tie(id.object, id.component) <= std::tie(previous.object, previous.component))
                return false;
            if (!row.revision || row.sourceTick > tick || row.teleportTick > row.sourceTick ||
                (row.rootMotion.simulationTick == 0) != (row.rootMotion.attempt == 0))
                return false;
            if (!ValidContinuation(row))
                return false;
            if (row.stance > CharacterStance::Custom || static_cast<std::uint16_t>(row.collisions) > 15)
                return false;
            if (row.stance == CharacterStance::Custom)
                return row.customRadius > 0 && row.customHalfHeight > 0 && std::isfinite(row.customRadius + row.customHalfHeight);
            return row.customRadius == 0 && row.customHalfHeight == 0;
        }

        std::uint32_t RecordBytes(const CharacterControllerStateV1 &row) {
            return BaseBytes + (row.ground ? GroundBytes : 0U) + (row.ground && row.ground->platform ? PlatformBytes : 0U);
        }

        /** @brief Hash the exact ordered length/digest table without retaining a second population. */
        class Evidence {
        public:
            explicit Evidence(Bytes header) {
                valid_ = world_.Update(std::as_bytes(std::span{WorldDomain})) && world_.Update(header);
            }

            bool Add(Bytes record) {
                const std::array fragments{Bytes{std::as_bytes(std::span{ControllerDomain})}, record.subspan(4)};
                const auto digest = ComputeSha256Fragments(fragments);
                const auto bytes = std::as_bytes(std::span{digest.bytes});
                return valid_ && table_.Update(record.first(4)) && table_.Update(bytes) && world_.Update(record.first(4)) &&
                       world_.Update(bytes);
            }

            bool Finish(Wire &wire) {
                for (auto digest : {table_.Finalize(), world_.Finalize()})
                    for (auto &byte : digest.bytes)
                        wire.Integer(byte);
                return valid_ && wire.Complete();
            }

        private:
            Sha256Builder table_;
            Sha256Builder world_;
            bool valid_{};
        };

        bool WriteRecord(std::span<std::byte> bytes, CharacterControllerStateV1 row, Evidence &proof) {
            auto length = RecordBytes(row);
            Wire writer{bytes};
            writer.Integer(length);
            return ControllerFields(writer, row) && !writer.Failed() && writer.Size() == bytes.size() && proof.Add(bytes);
        }

        bool ReadRecord(Bytes &remaining, CharacterControllerStateV1 &row, Evidence &proof) {
            Wire prefix{remaining};
            std::uint32_t length{};
            prefix.Integer(length);
            if (prefix.Failed() || length > remaining.size() - 4 || length < BaseBytes || length > BaseBytes + GroundBytes + PlatformBytes)
                return false;
            const auto record = remaining.first(4 + length);
            Wire reader{record.subspan(4)};
            if (!ControllerFields(reader, row) || !reader.Complete() || !proof.Add(record))
                return false;
            remaining = remaining.subspan(record.size());
            return true;
        }

        Decoded ReadPopulation(Bytes bytes, const Header &header, std::span<const CharacterStateBinding> roster) {
            CanonicalCharacterStateV1 result{header.value, {}};
            result.controllers.reserve(header.count);
            Evidence proof{bytes.first(HeaderBytes)};
            auto remaining = bytes.subspan(PrefixBytes);
            CharacterStateBinding previous;
            for (const auto &expected : roster) {
                auto &row = result.controllers.emplace_back();
                if (!ReadRecord(remaining, row, proof) || !ValidRow(row, header.value.committedTick, previous))
                    return Decoded::Failure(MakeError(CharacterErrors::RequestInvalid));
                if (row.binding != expected)
                    return Decoded::Failure(MakeError(CharacterErrors::DescriptorInvalid));
                previous = row.binding;
            }
            auto compare = Wire::Comparison(bytes.subspan(HeaderBytes, 2 * DigestBytes));
            if (!remaining.empty() || !proof.Finish(compare))
                return Decoded::Failure(MakeError(CharacterErrors::RequestInvalid));
            return Decoded::Success(std::move(result));
        }
    }  // namespace

    /** @copydoc CharacterStateCodecV1::Encode */
    Encoded CharacterStateCodecV1::Encode(const CanonicalCharacterStateV1 &state, CharacterStateLimits limits) {
        const auto count = state.controllers.size();
        if (count > std::min(limits.controllers, MaximumControllers))
            return Encoded::Failure(MakeError(CharacterErrors::CapacityExceeded));
        if (!ValidCut(state.header))
            return Encoded::Failure(MakeError(CharacterErrors::DescriptorInvalid));
        std::size_t size = PrefixBytes;
        for (const auto &row : state.controllers)
            size += 4 + RecordBytes(row);
        if (size > limits.bytes)
            return Encoded::Failure(MakeError(CharacterErrors::CapacityExceeded));
        try {
            std::vector<std::byte> output(size);
            std::span bytes{output};
            Wire writer{bytes.first(HeaderBytes)};
            Header header{Magic, Schema, state.header, static_cast<std::uint32_t>(count)};
            HeaderFields(writer, header);
            if (writer.Failed() || writer.Size() != HeaderBytes)
                return Encoded::Failure(MakeError(CharacterErrors::InvalidState));
            Evidence proof{bytes.first(HeaderBytes)};
            CharacterStateBinding previous;
            auto remaining = bytes.subspan(PrefixBytes);
            for (const auto &row : state.controllers) {
                const auto length = RecordBytes(row) + 4;
                if (!ValidRow(row, state.header.committedTick, previous) || !WriteRecord(remaining.first(length), row, proof))
                    return Encoded::Failure(MakeError(CharacterErrors::RequestInvalid));
                previous = row.binding;
                remaining = remaining.subspan(length);
            }
            Wire digests{bytes.subspan(HeaderBytes, 2 * DigestBytes)};
            if (!proof.Finish(digests))
                return Encoded::Failure(MakeError(CharacterErrors::InvalidState));
            return Encoded::Success(std::move(output));
        } catch (const std::bad_alloc &) {
            return Encoded::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
    }

    /** @copydoc CharacterStateCodecV1::Decode */
    Decoded CharacterStateCodecV1::Decode(Bytes bytes, const CharacterCheckpointHeaderV1 &expected,
                                          std::span<const CharacterStateBinding> roster, CharacterStateLimits limits) {
        if (bytes.size() > limits.bytes || roster.size() > std::min(limits.controllers, MaximumControllers))
            return Decoded::Failure(MakeError(CharacterErrors::CapacityExceeded));
        if (bytes.size() < PrefixBytes)
            return Decoded::Failure(MakeError(CharacterErrors::RequestInvalid));
        Wire reader{bytes.first(HeaderBytes)};
        Header header;
        HeaderFields(reader, header);
        if (!reader.Complete() || header.magic != Magic)
            return Decoded::Failure(MakeError(CharacterErrors::RequestInvalid));
        if (header.schema != Schema || header.value.semanticVersion != 1 || header.value.commandProtocol != 1)
            return Decoded::Failure(MakeError(CharacterErrors::OperationUnsupported));
        if (!ValidCut(expected) || header.value != expected || header.count != roster.size())
            return Decoded::Failure(MakeError(CharacterErrors::DescriptorInvalid));
        if (header.count > (bytes.size() - PrefixBytes) / (4 + BaseBytes))
            return Decoded::Failure(MakeError(CharacterErrors::RequestInvalid));
        try {
            return ReadPopulation(bytes, header, roster);
        } catch (const std::bad_alloc &) {
            return Decoded::Failure(MakeError(CharacterErrors::CapacityExceeded));
        }
    }
}  // namespace Horo::Character
