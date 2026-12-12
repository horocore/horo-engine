#include "Horo/Runtime/Save/SaveRepositoryCell.h"

#include "Horo/Foundation/Sha256.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <array>
#include <concepts>
#include <new>
#include <set>
#include <string_view>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Ticket = Result<SaveRepositoryTicket>;
        using Snapshot = Result<SaveRepositoryCellSnapshot>;
        using Keys = Result<SaveRepositoryCellKeys>;
        constexpr SaveRepositoryLimits Limits{};
        constexpr std::size_t IdentityBytes = 7 * SaveIdentityDetail::Bytes{}.size() + 3 * sizeof(std::uint32_t) + 1 + 2;
        using Identity = std::array<std::byte, IdentityBytes>;
        constexpr std::array Magic{std::byte{'H'}, std::byte{'S'}, std::byte{'C'}, std::byte{1}};
        constexpr std::size_t DigestBytes = Sha256Digest{}.bytes.size();
        constexpr std::size_t Overhead = Magic.size() + IdentityBytes + 2 * sizeof(std::uint64_t) + sizeof(std::uint32_t) + DigestBytes;

        /** @brief Emit fixed-width integers in little-endian wire order. */
        template <std::unsigned_integral T> auto LittleEndian(T value) noexcept {
            std::array<std::byte, sizeof(T)> result{};
            for (auto &byte : result) {
                byte = static_cast<std::byte>(value & 0xffU);
                value >>= 8U;
            }
            return result;
        }

        /** @brief Read one preflighted field and advance the bounded envelope view. */
        template <std::unsigned_integral T> T Consume(std::span<const std::byte> &bytes) noexcept {
            T value{};
            for (std::size_t i = 0; i < sizeof(T); ++i)
                value |= std::to_integer<T>(bytes[i]) << (8U * i);
            bytes = bytes.subspan(sizeof(T));
            return value;
        }

        /** @brief Scope, dataset and full tuple; no platform packing, epoch or transient streaming IDs. */
        Identity EncodeIdentity(const SaveRepositoryScope &scope, const SaveRepositoryCellId &cell) noexcept {
            Identity identity{};
            auto output = identity.begin();
            const auto append = [&output](const auto &part) {
                output = std::ranges::copy(std::as_bytes(std::span{part}), output).out;
            };
            append(scope.product.Bytes());
            append(scope.environment.Bytes());
            append(scope.owner.Bytes());
            append(scope.world.Bytes());
            append(scope.partition.Bytes());
            append(scope.timeline.Bytes());
            append(cell.dataset.Bytes());
            append(LittleEndian(static_cast<std::uint32_t>(cell.x)));
            append(LittleEndian(static_cast<std::uint32_t>(cell.y)));
            append(LittleEndian(static_cast<std::uint32_t>(cell.z)));
            *output++ = static_cast<std::byte>(cell.lod);
            append(LittleEndian(cell.layer));
            return identity;
        }

        /** @brief Derive one independent 128-bit namespace while retaining full identity evidence in the record. */
        template <class Id> Result<Id> Derive(std::string_view domain, const Identity &identity) {
            Sha256Builder hash;
            (void)hash.Update(std::as_bytes(std::span{domain}));
            (void)hash.Update(identity);
            SaveIdentityDetail::Bytes bytes{};
            std::ranges::copy_n(hash.Finalize().bytes.begin(), bytes.size(), bytes.begin());
            return Id::FromBytes(bytes);
        }

        /** @brief Seal the exact gameplay delta including the cooked base, schema and last write revision. */
        SaveRepositoryRecord Frame(const SaveRepositoryDirtyCell &change, SaveRepositoryKey key) {
            SaveRepositoryRecord record{key, change.baseline.schema, {}};
            auto &bytes = record.bytes;
            bytes.reserve(Overhead + change.canonical.size());
            const auto append = [&bytes](std::span<const std::byte> part) {
                bytes.insert(bytes.end(), part.begin(), part.end());
            };
            append(Magic);
            append(EncodeIdentity(change.captured.scope, change.baseline.cell));
            append(LittleEndian(change.baseline.cookedRevision));
            append(LittleEndian(change.baseline.schema.Value()));
            append(LittleEndian(change.captured.revision + 1));
            append(change.canonical);
            const auto digest = ComputeSha256(bytes);
            append(std::as_bytes(std::span{digest.bytes}));
            return record;
        }

        /** @brief Reject ambiguous or unavailable evidence, never turn a corrupt record into an empty delta. */
        Snapshot Decode(const SaveRepositoryHead &expected, const SaveRepositoryCellBaseline &baseline, const SaveRepositoryRecord &row) {
            const std::span<const std::byte> bytes{row.bytes};
            if (bytes.size() > Limits.payloadBytes)
                return Snapshot::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
            if (bytes.size() <= Overhead || !std::ranges::equal(bytes.first(Magic.size()), Magic))
                return Snapshot::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
            auto body = bytes.first(bytes.size() - DigestBytes);
            const auto digest = ComputeSha256(body);
            if (!std::ranges::equal(bytes.last(DigestBytes), std::as_bytes(std::span{digest.bytes})))
                return Snapshot::Failure(MakeError(SaveErrors::ArchiveContentHashMismatch));
            body = body.subspan(Magic.size());
            if (!std::ranges::equal(body.first(IdentityBytes), EncodeIdentity(expected.scope, baseline.cell)))
                return Snapshot::Failure(MakeError(SaveErrors::IdentityInvalid));
            body = body.subspan(IdentityBytes);
            const auto cooked = Consume<std::uint64_t>(body);
            const auto schema = Consume<std::uint32_t>(body);
            const auto revision = Consume<std::uint64_t>(body);
            if (schema != row.schema.Value() || revision < 2 || revision > expected.revision)
                return Snapshot::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
            if (schema != baseline.schema.Value() || cooked != baseline.cookedRevision)
                return Snapshot::Failure(MakeError(SaveErrors::MigrationSourceUnsupported));
            try {
                return Snapshot::Success({revision, {body.begin(), body.end()}});
            } catch (const std::bad_alloc &) {
                return Snapshot::Failure(MakeError(SaveErrors::OperationAllocationFailed));
            }
        }
    }  // namespace

    /** @copydoc SaveRepositoryCellKeysFor */
    Result<SaveRepositoryCellKeys> SaveRepositoryCellKeysFor(const SaveRepositoryScope &scope, const SaveRepositoryCellId &cell) {
        if (!scope.IsValid() || !cell.dataset.IsValid() || cell.layer == std::numeric_limits<std::uint16_t>::max())
            return Keys::Failure(MakeError(SaveErrors::IdentityInvalid));
        const auto identity = EncodeIdentity(scope, cell);
        const auto record = Derive<SaveRecordId>("horo.save.cell.record/v1", identity);
        const auto owner = Derive<SaveEntityOwnerId>("horo.save.cell.owner/v1", identity);
        if (!record.HasValue() || !owner.HasValue())
            return Keys::Failure(MakeError(SaveErrors::IdentityInvalid));
        return Keys::Success({{SaveRepositoryKind::World, record.Value()}, owner.Value()});
    }

    /** @copydoc SubmitSaveRepositoryCells */
    Result<SaveRepositoryTicket> SubmitSaveRepositoryCells(ISaveRepository &repository, const SaveRepositoryHead &expected,
                                                           SaveRepositoryMutationId mutation,
                                                           std::span<const SaveRepositoryDirtyCell> dirty, CancellationToken cancellation) {
        if (!expected.IsValid() || !mutation.IsValid() || dirty.empty())
            return Ticket::Failure(MakeError(SaveErrors::OperationInvalid));
        if (dirty.size() > Limits.batchRecords || expected.revision == std::numeric_limits<std::uint64_t>::max())
            return Ticket::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
        try {
            SaveRepositoryTransaction write{mutation, {}};
            write.records.reserve(dirty.size());
            std::set<SaveEntityOwnerId> owners;
            auto remaining = Limits.payloadBytes;
            for (const auto &change : dirty) {
                if (change.captured != expected)
                    return Ticket::Failure(MakeError(SaveErrors::GenerationStale));
                if (!change.baseline.schema.IsValid() || !change.baseline.cookedRevision || change.canonical.empty())
                    return Ticket::Failure(MakeError(SaveErrors::CaptureRecordInvalid));
                if (remaining < Overhead || change.canonical.size() > remaining - Overhead)
                    return Ticket::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
                remaining -= Overhead + change.canonical.size();
                const auto keys = SaveRepositoryCellKeysFor(expected.scope, change.baseline.cell);
                if (keys.HasError())
                    return Ticket::Failure(keys.ErrorValue());
                if (!owners.insert(keys.Value().owner).second)
                    return Ticket::Failure(MakeError(SaveErrors::IdentityDuplicate));
                write.records.push_back(Frame(change, keys.Value().record));
            }
            std::ranges::sort(write.records, {}, &SaveRepositoryRecord::key);
            if (std::ranges::adjacent_find(write.records, {}, &SaveRepositoryRecord::key) != write.records.end())
                return Ticket::Failure(MakeError(SaveErrors::IdentityDuplicate));
            return repository.Submit(expected, std::move(write), std::move(cancellation));
        } catch (const std::bad_alloc &) {
            return Ticket::Failure(MakeError(SaveErrors::OperationAllocationFailed));
        }
    }

    /** @copydoc RestoreSaveRepositoryCell */
    Result<SaveRepositoryCellSnapshot> RestoreSaveRepositoryCell(const SaveRepositoryHead &expected,
                                                                 const SaveRepositoryCellBaseline &baseline,
                                                                 const SaveRepositoryResult &page) {
        if (!expected.IsValid() || page.head != expected || (page.next && page.next->head != expected))
            return Snapshot::Failure(MakeError(SaveErrors::GenerationStale));
        if (page.status != SaveRepositoryStatus::Page || page.commit != SaveOperationCommitOutcome::NotCommitted ||
            !baseline.schema.IsValid() || !baseline.cookedRevision)
            return Snapshot::Failure(MakeError(SaveErrors::OperationInvalid));
        if (page.records.size() > Limits.batchRecords)
            return Snapshot::Failure(MakeError(SaveErrors::LifecycleCapacityExceeded));
        if (page.next && (page.records.empty() || page.next->after != page.records.back().key))
            return Snapshot::Failure(MakeError(SaveErrors::OperationInvalid));
        const auto keys = SaveRepositoryCellKeysFor(expected.scope, baseline.cell);
        if (keys.HasError())
            return Snapshot::Failure(keys.ErrorValue());
        const SaveRepositoryRecord *match{};
        const SaveRepositoryKey *previous{};
        for (const auto &row : page.records) {
            if (previous && row.key <= *previous)
                return Snapshot::Failure(MakeError(SaveErrors::OperationInvalid));
            previous = &row.key;
            if (row.key == keys.Value().record)
                match = &row;
        }
        if (!match)
            return Snapshot::Failure(MakeError(SaveErrors::ReferenceInvalid));
        return Decode(expected, baseline, *match);
    }

    /** @copydoc ResolveSaveRepositoryCellReference */
    Result<SaveRepositoryCellFixup> ResolveSaveRepositoryCellReference(const SavePersistentEntitySnapshot &entities,
                                                                       const SaveRepositoryHead &expected,
                                                                       const SaveRepositoryCellReference &reference,
                                                                       std::optional<SaveRepositoryCellActivation> active) {
        using Fixup = Result<SaveRepositoryCellFixup>;
        if (!expected.IsValid() || entities.Head() != expected || (active && active->head != expected))
            return Fixup::Failure(MakeError(SaveErrors::GenerationStale));
        if (reference.scope != expected.scope || !reference.target.identity.IsValid() || !reference.target.incarnation)
            return Fixup::Failure(MakeError(SaveErrors::ReferenceInvalid));
        const auto row = entities.Find(reference.target.identity);
        if (!row || !row->owner || row->generation != reference.target.incarnation)
            return Fixup::Failure(MakeError(SaveErrors::ReferenceResolutionInvalid));
        SaveRepositoryCellFixup result{*row->owner, std::nullopt};
        if (active) {
            const auto keys = SaveRepositoryCellKeysFor(expected.scope, active->cell);
            if (keys.HasError())
                return Fixup::Failure(keys.ErrorValue());
            if (keys.Value().owner == result.owner)
                result.resolved = reference.target;
        }
        return Fixup::Success(result);
    }
}  // namespace Horo::Runtime
