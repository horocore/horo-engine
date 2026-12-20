#include "Horo/Network/NetworkInitialStateStream.h"

#include "Horo/Network/NetworkErrors.h"
#include "NetworkAdmissionWire.h"
#include "ReplicationStateCodecInternal.h"

#include <algorithm>
#include <new>
#include <utility>

namespace Horo::Network {
    namespace {
        using AdmissionWire::Reader;
        using AdmissionWire::Writer;
        constexpr std::uint16_t Version = 2;
        constexpr std::size_t ScopeBytes = 28;
        constexpr std::size_t ManifestBytes = ScopeBytes + 6;
        constexpr std::size_t MaximumRecords = ReplicationWorldLimits{}.maximumObjects;
        constexpr std::size_t MinimumRecordBytes = StateCodecDetail::HeaderBytes;
        constexpr std::size_t MaximumRecordBytes = 16 * 1024 * 1024;
        static_assert(NetworkInitialStateSegmentHeaderBytes == ScopeBytes + 36);

        enum class FrameKind : std::uint16_t {
            Manifest = 1,
            Segment = 2,
            Receipt = 3
        };

        template <typename T> Result<T> Reject(const ErrorCodeDescriptor &error = NetworkErrors::MessageEnvelopeInvalid) {
            return Result<T>::Failure(MakeError(error));
        }

        /** @brief Writes the scope shared by the manifest and every segment. */
        bool WriteScope(Writer &writer, FrameKind kind, NetworkInitialStateStamp snapshot) {
            return writer.Number(Version, 2) && writer.Number(static_cast<std::uint16_t>(kind), 2) &&
                   writer.Number(snapshot.session.Value(), 8) && writer.Number(snapshot.authority.Value(), 8) &&
                   writer.Number(snapshot.tick, 8);
        }

        /** @brief Checks an encoded record's scope and payload budget without decoding its fields. */
        bool ValidRecord(const ReplicationInitialStateSnapshot &snapshot, const ReplicationInitialStateRecord &record) {
            const auto &ownership = record.ownership;
            return ownership.object.IsValid() && ownership.object.Epoch() == snapshot.authority && ownership.revision.IsValid() &&
                   (!ownership.autonomousOwner || ownership.autonomousOwner->IsValid()) && record.wire.size() >= MinimumRecordBytes &&
                   record.wire.size() <= MaximumRecordBytes;
        }

        /** @brief Require a single live generation per slot in ascending slot order and compute the bounded wire total. */
        Result<std::size_t> InventoryBytes(const ReplicationInitialStateSnapshot &snapshot) {
            std::size_t total{};
            std::uint64_t previousSlot{};
            for (const auto &record : snapshot.records) {
                if (!ValidRecord(snapshot, record) || record.ownership.object.Slot() <= previousSlot)
                    return Reject<std::size_t>();
                if (record.wire.size() > MaximumNetworkInitialStateWireBytes - total)
                    return Reject<std::size_t>(NetworkErrors::MessageEnvelopeCapacityExceeded);
                previousSlot = record.ownership.object.Slot();
                total += record.wire.size();
            }
            return Result<std::size_t>::Success(total);
        }

        /** @brief Limits scope validity before reading per-record fields. */
        bool ValidScope(const ReplicationInitialStateSnapshot &snapshot) {
            return snapshot.session.IsValid() && snapshot.authority.IsValid() && snapshot.tick != 0;
        }

        /** @brief Verifies the aggregate size can hold exactly the given number of records. */
        bool ValidRecordBudget(std::uint64_t count, std::uint64_t bytes) {
            return bytes >= count * MinimumRecordBytes && bytes <= count * MaximumRecordBytes;
        }

        /** @brief Frame metadata and payload borrowed for the duration of admission. */
        struct FrameView final {
            FrameKind kind{};
            std::uint64_t session{};
            std::uint64_t epoch{};
            std::uint64_t tick{};
            std::span<const std::byte> body;
        };

        /** @brief Reads the fixed version and rejects unknown frame kinds before reading the scope. */
        bool ReadFrameKind(Reader &reader, FrameKind &kind) {
            std::uint16_t version{};
            return reader.Number(version, 2) && version == Version && reader.Number(kind, 2) && kind >= FrameKind::Manifest &&
                   kind <= FrameKind::Receipt;
        }

        /** @brief Admits a versioned manifest or segment up to the Control frame ceiling. */
        Result<FrameView> ReadFrame(std::span<const std::byte> payload) {
            if (payload.size() > MaximumNetworkInitialStateFrameBytes)
                return Reject<FrameView>(NetworkErrors::MessageEnvelopeCapacityExceeded);
            Reader reader{payload};
            FrameView frame;
            if (!ReadFrameKind(reader, frame.kind) || !reader.Number(frame.session, 8) || !reader.Number(frame.epoch, 8) ||
                !reader.Number(frame.tick, 8) || frame.tick == 0)
                return Reject<FrameView>();
            frame.body = payload.subspan(ScopeBytes);
            return Result<FrameView>::Success(frame);
        }

        /** @brief Matches only the negotiated raw-payload route and its exact schema version. */
        bool MatchesControl(const MessageEnvelope &message, const MessageIdentityDescriptor &route) {
            return message.fields.empty() && message.protocol == route.protocol && message.message == route.id &&
                   message.schema == route.schema && message.schemaVersion == route.version;
        }

        /** @brief Compares the context to the canonical owner of the admitted peer. */
        bool MatchesPeer(const InboundMessageContext &context, const ReplicationInboundAuthority &authority) {
            return context.connection == authority.connection && context.session == authority.session &&
                   context.generation == authority.generation;
        }

        /** @brief Rejects foreign or invalid session and authority identities before retaining bytes. */
        bool MatchesWorld(const FrameView &frame, const ReplicationInboundAuthority &authority) {
            return authority.networkSession.IsValid() && authority.epoch.IsValid() && frame.session == authority.networkSession.Value() &&
                   frame.epoch == authority.epoch.Value();
        }

        /** @brief Only manifest and segment frames for the admitted world may enter the inbox. */
        Result<FrameView> ReadTransferFrame(std::span<const std::byte> payload, const ReplicationInboundAuthority &authority) {
            auto decoded = ReadFrame(payload);
            if (decoded.HasError())
                return decoded;
            if (decoded.Value().kind == FrameKind::Receipt)
                return Reject<FrameView>();
            if (!MatchesWorld(decoded.Value(), authority))
                return Reject<FrameView>(NetworkErrors::ReplicationWorldStale);
            return decoded;
        }

        /** @brief Snapshot chunk that borrows only the admitted envelope payload. */
        struct SegmentView final {
            ReplicationInitialOwnership ownership;
            std::size_t total{};
            std::size_t offset{};
            std::span<const std::byte> bytes;
        };

        /** @brief Reads the revision and optional session-scoped owner before assembling a field record. */
        Result<ReplicationInitialOwnership> ReadOwnership(Reader &reader, NetworkObjectId object) {
            std::uint64_t revision{}, owner{};
            if (!reader.Number(revision, 8) || !reader.Number(owner, 8))
                return Reject<ReplicationInitialOwnership>();
            auto roleRevision = ReplicationRoleRevision::Create(revision);
            if (roleRevision.HasError())
                return Reject<ReplicationInitialOwnership>();
            ReplicationInitialOwnership ownership{object, roleRevision.Value(), {}};
            if (owner != 0)
                ownership.autonomousOwner = NetworkPeerId::Create(owner).Value();
            return Result<ReplicationInitialOwnership>::Success(ownership);
        }

        /** @brief Verifies that a nonempty segment lies within its declared record. */
        bool ContainsSegment(std::size_t total, std::size_t offset, std::size_t count) {
            return total >= MinimumRecordBytes && total <= MaximumRecordBytes && offset < total && count != 0 && count <= total - offset;
        }

        /** @brief Rejects empty, truncated and overflowing slices before any assembly allocation. */
        Result<SegmentView> ReadSegment(std::span<const std::byte> body, ReplicationAuthorityEpoch epoch) {
            Reader reader{body};
            std::uint64_t slot{};
            std::uint32_t generation{}, total{}, offset{};
            if (!reader.Number(slot, 8) || !reader.Number(generation, 4) || !reader.Number(total, 4) || !reader.Number(offset, 4))
                return Reject<SegmentView>();
            auto object = NetworkObjectId::Create(epoch, slot, generation);
            if (object.HasError())
                return Reject<SegmentView>();
            auto ownership = ReadOwnership(reader, object.Value());
            if (ownership.HasError())
                return Result<SegmentView>::Failure(ownership.ErrorValue());
            const auto bytes = body.subspan(NetworkInitialStateSegmentHeaderBytes - ScopeBytes);
            if (!ContainsSegment(total, offset, bytes.size()))
                return Reject<SegmentView>();
            return Result<SegmentView>::Success({ownership.Value(), total, offset, bytes});
        }

        /** @brief Writes the record identity, bounds and exact bytes of a checked segment. */
        bool WriteSegment(Writer &writer, const SegmentView &segment) {
            const auto &ownership = segment.ownership;
            return writer.Number(ownership.object.Slot(), 8) && writer.Number(ownership.object.Generation(), 4) &&
                   writer.Number(segment.total, 4) && writer.Number(segment.offset, 4) && writer.Number(ownership.revision.Value(), 8) &&
                   writer.Number(ownership.autonomousOwner.value_or(NetworkPeerId{}).Value(), 8) && writer.Bytes(segment.bytes);
        }

        /** @brief Converts raw header fields into a typed world occurrence and tick. */
        Result<NetworkInitialStateStamp> ToStamp(const FrameView &frame) {
            const auto session = NetworkSessionGeneration::Create(frame.session);
            const auto authority = ReplicationAuthorityEpoch::Create(frame.epoch);
            if (session.HasError() || authority.HasError())
                return Reject<NetworkInitialStateStamp>();
            return Result<NetworkInitialStateStamp>::Success({session.Value(), authority.Value(), frame.tick});
        }
    }  // namespace

    /** @copydoc ProjectInitialReplicationRole */
    Result<ReplicationRoleBinding> ProjectInitialReplicationRole(const ReplicationInitialOwnership &ownership,
                                                                 const NetworkObjectMappingEntry &mapping, NetworkSessionGeneration session,
                                                                 NetworkPeerId recipient) {
        if (ownership.object != mapping.object)
            return Reject<ReplicationRoleBinding>(NetworkErrors::ReplicationWorldStale);
        const ReplicationRoleBinding authority{ownership.revision,
                                               session,
                                               mapping.object,
                                               mapping.provenance.schema,
                                               mapping.provenance.schemaVersion,
                                               ReplicationExecutionRole::AuthorityServer,
                                               {},
                                               ownership.autonomousOwner};
        auto projection = authority.ProjectRecipient(recipient);
        if (projection.HasError())
            return Reject<ReplicationRoleBinding>(NetworkErrors::ReplicationDescriptorIncompatible);
        return projection;
    }

    /** @copydoc ReadNetworkInitialStateStamp */
    Result<NetworkInitialStateStamp> ReadNetworkInitialStateStamp(std::span<const std::byte> payload) {
        const auto frame = ReadFrame(payload);
        if (frame.HasError())
            return Result<NetworkInitialStateStamp>::Failure(frame.ErrorValue());
        if (frame.Value().kind == FrameKind::Receipt)
            return Reject<NetworkInitialStateStamp>();
        return ToStamp(frame.Value());
    }

    /** @copydoc EncodeNetworkInitialStateReceipt */
    Result<std::vector<std::byte>> EncodeNetworkInitialStateReceipt(NetworkInitialStateStamp stamp) {
        if (!stamp.session.IsValid() || !stamp.authority.IsValid() || stamp.tick == 0)
            return Reject<std::vector<std::byte>>();
        try {
            std::vector<std::byte> bytes(ScopeBytes);
            Writer writer{bytes};
            if (!WriteScope(writer, FrameKind::Receipt, stamp))
                return Reject<std::vector<std::byte>>();
            return Result<std::vector<std::byte>>::Success(std::move(bytes));
        } catch (const std::bad_alloc &) {
            return Reject<std::vector<std::byte>>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
    }

    /** @copydoc DecodeNetworkInitialStateReceipt */
    Result<NetworkInitialStateStamp> DecodeNetworkInitialStateReceipt(std::span<const std::byte> payload) {
        const auto frame = ReadFrame(payload);
        if (frame.HasError())
            return Result<NetworkInitialStateStamp>::Failure(frame.ErrorValue());
        if (frame.Value().kind != FrameKind::Receipt || !frame.Value().body.empty())
            return Reject<NetworkInitialStateStamp>();
        return ToStamp(frame.Value());
    }

    /** @copydoc EncodeNetworkInitialStateManifest */
    Result<std::vector<std::byte>> EncodeNetworkInitialStateManifest(const ReplicationInitialStateSnapshot &snapshot) {
        if (!ValidScope(snapshot))
            return Reject<std::vector<std::byte>>();
        if (snapshot.records.size() > MaximumRecords)
            return Reject<std::vector<std::byte>>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        const auto total = InventoryBytes(snapshot);
        if (total.HasError())
            return Result<std::vector<std::byte>>::Failure(total.ErrorValue());
        try {
            std::vector<std::byte> bytes(ManifestBytes);
            Writer writer{bytes};
            if (!WriteScope(writer, FrameKind::Manifest, {snapshot.session, snapshot.authority, snapshot.tick}) ||
                !writer.Number(snapshot.records.size(), 2) || !writer.Number(total.Value(), 4))
                return Reject<std::vector<std::byte>>();
            return Result<std::vector<std::byte>>::Success(std::move(bytes));
        } catch (const std::bad_alloc &) {
            return Reject<std::vector<std::byte>>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
    }

    /** @copydoc EncodeNetworkInitialStateSegment */
    Result<NetworkInitialStateSegment> EncodeNetworkInitialStateSegment(const ReplicationInitialStateSnapshot &snapshot, std::size_t index,
                                                                        std::size_t offset, std::size_t maximumPayloadBytes) {
        if (!ValidScope(snapshot) || index >= snapshot.records.size())
            return Reject<NetworkInitialStateSegment>();
        if (maximumPayloadBytes <= NetworkInitialStateSegmentHeaderBytes || maximumPayloadBytes > MaximumNetworkInitialStateFrameBytes)
            return Reject<NetworkInitialStateSegment>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        const auto &record = snapshot.records[index];
        if (!ValidRecord(snapshot, record) || offset >= record.wire.size())
            return Reject<NetworkInitialStateSegment>();
        const auto count = std::min(maximumPayloadBytes - NetworkInitialStateSegmentHeaderBytes, record.wire.size() - offset);
        const SegmentView segment{record.ownership, record.wire.size(), offset, std::span{record.wire}.subspan(offset, count)};
        try {
            std::vector<std::byte> bytes(NetworkInitialStateSegmentHeaderBytes + count);
            Writer writer{bytes};
            if (!WriteScope(writer, FrameKind::Segment, {snapshot.session, snapshot.authority, snapshot.tick}) ||
                !WriteSegment(writer, segment))
                return Reject<NetworkInitialStateSegment>();
            return Result<NetworkInitialStateSegment>::Success({std::move(bytes), offset + count});
        } catch (const std::bad_alloc &) {
            return Reject<NetworkInitialStateSegment>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
    }

    /** @copydoc NetworkInitialStateInbox::NetworkInitialStateInbox */
    NetworkInitialStateInbox::NetworkInitialStateInbox(ReplicationInboundAuthority authority, MessageIdentityDescriptor message,
                                                       std::size_t maximumWireBytes) noexcept
        : authority_(std::move(authority)), message_(message), maximumWireBytes_(maximumWireBytes) {}

    /** @copydoc NetworkInitialStateInbox::Handle */
    Result<void> NetworkInitialStateInbox::Handle(const MessageEnvelope &) {
        return Reject<void>(NetworkErrors::GameplayDispatchRejected);
    }

    /** @copydoc NetworkInitialStateInbox::Admit */
    Result<void> NetworkInitialStateInbox::Admit(const InboundMessageContext &context, const MessageEnvelope &message) const {
        if (std::this_thread::get_id() != owner_ || transferred_ || !authority_.session || context.cancellation.IsCancellationRequested())
            return Reject<void>(NetworkErrors::NetworkModeUnavailable);
        if (!MatchesPeer(context, authority_))
            return Reject<void>(NetworkErrors::NetworkModeStale);
        if (context.delivery != DeliveryPolicy::ReliableOrdered || !MatchesControl(message, message_) ||
            message_.protocol != authority_.protocol || message_.id != authority_.message)
            return Reject<void>(NetworkErrors::GameplayDispatchRejected);
        return authority_.session->AdmitGameplay(context.connection, context.generation, context.ownerTick);
    }

    /** @copydoc NetworkInitialStateInbox::HandleAdmitted */
    Result<void> NetworkInitialStateInbox::HandleAdmitted(const InboundMessageContext &context, const MessageEnvelope &message) {
        if (auto admitted = Admit(context, message); admitted.HasError())
            return admitted;
        if (delivery_.IsCancellationRequested())
            return Reject<void>(NetworkErrors::SessionCancelled);
        // A dispatcher registration owns one cancellation scope for the entire transfer.
        if (begun_ && context.cancellation != delivery_)
            return Reject<void>(NetworkErrors::NetworkModeStale);
        const auto decoded = ReadTransferFrame(message.payload, authority_);
        if (decoded.HasError())
            return Result<void>::Failure(decoded.ErrorValue());
        const auto &frame = decoded.Value();
        if (frame.kind == FrameKind::Segment)
            return Append(frame.tick, frame.body);
        auto accepted = Begin(frame.tick, frame.body);
        if (accepted.HasValue())
            delivery_ = context.cancellation;
        return accepted;
    }

    /** @copydoc NetworkInitialStateInbox::Begin */
    Result<void> NetworkInitialStateInbox::Begin(std::uint64_t tick, std::span<const std::byte> body) {
        Reader reader{body};
        std::uint16_t count{};
        std::uint32_t bytes{};
        if (begun_ || !reader.Number(count, 2) || !reader.Number(bytes, 4) || !reader.Done())
            return Reject<void>();
        if (count > MaximumRecords || bytes > std::min(maximumWireBytes_, MaximumNetworkInitialStateWireBytes))
            return Reject<void>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        if (!ValidRecordBudget(count, bytes))
            return Reject<void>();
        try {
            snapshot_.records.reserve(count);
            snapshot_.session = authority_.networkSession;
            snapshot_.authority = authority_.epoch;
            snapshot_.tick = tick;
            expectedRecords_ = count;
            remainingBytes_ = bytes;
            begun_ = true;
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Reject<void>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
    }

    /** @copydoc NetworkInitialStateInbox::Append */
    Result<void> NetworkInitialStateInbox::Append(std::uint64_t tick, std::span<const std::byte> body) {
        if (!begun_ || Complete() || tick != snapshot_.tick)
            return Reject<void>();
        auto decoded = ReadSegment(body, snapshot_.authority);
        if (decoded.HasError())
            return Result<void>::Failure(decoded.ErrorValue());
        const auto &segment = decoded.Value();
        if (auto prepared = PrepareRecord(segment.ownership, segment.total, segment.offset); prepared.HasError())
            return prepared;
        auto &record = snapshot_.records.back();
        record.wire.insert(record.wire.end(), segment.bytes.begin(), segment.bytes.end());
        remainingBytes_ -= segment.bytes.size();
        if (record.wire.size() == pendingBytes_)
            pendingBytes_ = 0;
        return Result<void>::Success();
    }

    /** @copydoc NetworkInitialStateInbox::PrepareRecord */
    Result<void> NetworkInitialStateInbox::PrepareRecord(const ReplicationInitialOwnership &ownership, std::size_t total,
                                                         std::size_t offset) {
        if (pendingBytes_ == 0)
            return offset == 0 ? StartRecord(ownership, total) : Reject<void>();
        const auto &record = snapshot_.records.back();
        if (ownership != record.ownership || offset != record.wire.size() || total != pendingBytes_)
            return Reject<void>();
        return Result<void>::Success();
    }

    /** @copydoc NetworkInitialStateInbox::StartRecord */
    Result<void> NetworkInitialStateInbox::StartRecord(const ReplicationInitialOwnership &ownership, std::size_t bytes) {
        if (snapshot_.records.size() >= expectedRecords_ || bytes > remainingBytes_)
            return Reject<void>();
        if (!snapshot_.records.empty() && snapshot_.records.back().ownership.object.Slot() >= ownership.object.Slot())
            return Reject<void>();
        const auto remainingRecords = expectedRecords_ - snapshot_.records.size() - 1;
        if (!ValidRecordBudget(remainingRecords, remainingBytes_ - bytes))
            return Reject<void>();
        try {
            ReplicationInitialStateRecord record{ownership};
            record.wire.reserve(bytes);
            snapshot_.records.push_back(std::move(record));
            pendingBytes_ = bytes;
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Reject<void>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
    }

    /** @copydoc NetworkInitialStateInbox::Complete */
    bool NetworkInitialStateInbox::Complete() const noexcept {
        return begun_ && pendingBytes_ == 0 && remainingBytes_ == 0 && snapshot_.records.size() == expectedRecords_;
    }

    /** @copydoc NetworkInitialStateInbox::Ready */
    bool NetworkInitialStateInbox::Ready() const noexcept {
        return std::this_thread::get_id() == owner_ && !transferred_ && Complete();
    }

    /** @copydoc NetworkInitialStateInbox::ReadyRecordCount */
    std::optional<std::size_t> NetworkInitialStateInbox::ReadyRecordCount() const noexcept {
        return Ready() ? std::optional{expectedRecords_} : std::nullopt;
    }

    /** @copydoc NetworkInitialStateInbox::ReadOwnership */
    Result<std::vector<ReplicationInitialOwnership>> NetworkInitialStateInbox::ReadOwnership(std::uint64_t now) const {
        using Outcome = Result<std::vector<ReplicationInitialOwnership>>;
        if (!Ready() || !authority_.session || delivery_.IsCancellationRequested())
            return Reject<std::vector<ReplicationInitialOwnership>>(NetworkErrors::NetworkModeUnavailable);
        if (auto admitted = authority_.session->AdmitGameplay(authority_.connection, authority_.generation, now); admitted.HasError())
            return Outcome::Failure(admitted.ErrorValue());
        try {
            std::vector<ReplicationInitialOwnership> ownership;
            ownership.reserve(snapshot_.records.size());
            for (const auto &record : snapshot_.records)
                ownership.push_back(record.ownership);
            return Outcome::Success(std::move(ownership));
        } catch (const std::bad_alloc &) {
            return Reject<std::vector<ReplicationInitialOwnership>>(NetworkErrors::MessageEnvelopeCapacityExceeded);
        }
    }

    /** @copydoc NetworkInitialStateInbox::Take */
    Result<ReplicationInitialStateSnapshot> NetworkInitialStateInbox::Take(std::uint64_t now) {
        if (std::this_thread::get_id() != owner_ || transferred_ || !authority_.session)
            return Reject<ReplicationInitialStateSnapshot>(NetworkErrors::NetworkModeUnavailable);
        const auto admitted = authority_.session->AdmitGameplay(authority_.connection, authority_.generation, now);
        const bool cancelled = delivery_.IsCancellationRequested();
        if (cancelled || admitted.HasError()) {
            transferred_ = true;
            snapshot_ = {};
            if (cancelled)
                return Reject<ReplicationInitialStateSnapshot>(NetworkErrors::SessionCancelled);
            return Result<ReplicationInitialStateSnapshot>::Failure(admitted.ErrorValue());
        }
        if (!Complete())
            return Reject<ReplicationInitialStateSnapshot>(NetworkErrors::NetworkModeUnavailable);
        transferred_ = true;
        return Result<ReplicationInitialStateSnapshot>::Success(std::move(snapshot_));
    }

    /** @copydoc NetworkInitialStateInbox::ApplyCompleted */
    Result<ReplicationApplyReport> NetworkInitialStateInbox::ApplyCompleted(ReplicationInboundApply &receiver,
                                                                            const ReplicationWorldWorkRequest &request, std::uint64_t now) {
        if (std::this_thread::get_id() != owner_)
            return Reject<ReplicationApplyReport>(NetworkErrors::NetworkModeUnavailable);
        if (const auto checked = receiver.CheckInitialSource(authority_, request, now); checked.HasError())
            return Result<ReplicationApplyReport>::Failure(checked.ErrorValue());
        auto snapshot = Take(now);
        if (snapshot.HasError()) {
            if (!transferred_)
                return Result<ReplicationApplyReport>::Success({});
            return Result<ReplicationApplyReport>::Failure(snapshot.ErrorValue());
        }
        if (auto staged = receiver.StageInitialSnapshot(snapshot.Value(), request, now, delivery_); staged.HasError())
            return Result<ReplicationApplyReport>::Failure(staged.ErrorValue());
        auto published = receiver.ApplyAtSafePoint(request, now);
        if (published.HasError())
            receiver.DiscardPending();
        return published;
    }
}  // namespace Horo::Network
