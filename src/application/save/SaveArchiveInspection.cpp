#include "Horo/Application/SaveArchiveInspection.h"

#include "Horo/Runtime/Save/SaveArchiveReader.h"
#include "Horo/Runtime/Save/SaveDiagnostics.h"

#include <algorithm>
#include <new>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using Inspection = Result<SaveArchiveInspection>;
        constexpr std::string_view Suffix{".horosave"};
        constexpr std::size_t MaximumBytes = 16U << 20U;
        constexpr std::size_t MaximumCandidates = 128;

        /** @brief Intersects every nested storage limit with the external read ceiling. */
        SaveArchiveReaderLimits InspectionLimits() {
            SaveArchiveReaderLimits limits;
            limits.maximumArchiveBytes = MaximumBytes;
            limits.maximumStoredPayloadBytes = MaximumBytes;
            limits.chunks.maximumStoredChunkBytes = MaximumBytes;
            limits.chunks.maximumPayloadBytes = MaximumBytes;
            limits.maximumReadWorkBytes = 256ULL << 20U;
            return limits;
        }

        /** @brief Rejects a signed source before any decode because this inspection profile owns no trust roots. */
        Result<void> VerifyChunks(const ValidatedSaveArchive &archive, const Platform::ProjectReadContext &context) {
            if (archive.Signature().algorithm != SaveArchiveSignatureAlgorithm::None)
                return Result<void>::Failure(MakeError(SaveErrors::ProtectionUnavailable));
            for (const auto &entry : archive.Directory().Entries()) {
                if (const auto active = Platform::CheckProjectReadContext(context); active.HasError())
                    return active;
                const auto decoded = archive.SelectChunk(entry.record);
                if (decoded.HasError())
                    return Result<void>::Failure(RedactSaveDiagnosticError(decoded.ErrorValue()));
                if (!decoded.Value())
                    return Result<void>::Failure(MakeError(SaveErrors::ArchiveDirectoryInvalid));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc ListSaveArchiveCopies */
    Result<std::vector<SaveGameSlotId>> ListSaveArchiveCopies(const Platform::IProjectReadFiles &files,
                                                              const Platform::ProjectReadContext &context) {
        using Outcome = Result<std::vector<SaveGameSlotId>>;
        try {
            const auto inventory = files.Inventory("", Platform::ProjectInventoryDepth::Children, context,
                                                   {.maximumEntries = 4096, .maximumManifestBytes = 1U << 20U});
            if (inventory.HasError())
                return Outcome::Failure(inventory.ErrorValue());
            std::vector<SaveGameSlotId> slots;
            for (const auto &entry : inventory.Value().entries) {
                if (entry.kind != Platform::ProjectInventoryKind::Regular || !entry.path.ends_with(Suffix))
                    continue;
                auto name = std::string_view{entry.path};
                name.remove_suffix(Suffix.size());
                const auto slot = SaveGameSlotId::Parse(name);
                if (slot.HasError())
                    continue;
                if (slots.size() == MaximumCandidates)
                    return Outcome::Failure(MakeError(SaveErrors::SlotMetadataLimitExceeded));
                slots.push_back(slot.Value());
            }
            std::ranges::sort(slots);
            if (auto active = Platform::CheckProjectReadContext(context); active.HasError())
                return Outcome::Failure(active.ErrorValue());
            return Outcome::Success(std::move(slots));
        } catch (const std::bad_alloc &) {
            return Outcome::Failure(MakeError(SaveErrors::ArchiveAllocationFailed));
        }
    }

    /** @copydoc InspectSaveArchiveCopy */
    Result<SaveArchiveInspection> InspectSaveArchiveCopy(const Platform::IProjectReadFiles &files,
                                                         const Platform::ProjectReadContext &context, const SaveGameSlotId slot,
                                                         const std::optional<SlotGenerationId> expected, const SaveInspectionDepth depth) {
        if (!slot.IsValid() || (expected && !expected->IsValid()) ||
            (depth != SaveInspectionDepth::Metadata && depth != SaveInspectionDepth::Chunks))
            return Inspection::Failure(MakeError(SaveErrors::StorageOperationInvalid));
        try {
            const auto path = slot.ToString().append(Suffix);
            const auto snapshot = files.SourceText(path, context, {.maximumFileBytes = MaximumBytes});
            if (snapshot.HasError())
                return Inspection::Failure(snapshot.ErrorValue());
            const auto &copy = snapshot.Value();
            if (!copy.text || copy.projectIdentity != context.projectIdentity || copy.projectGeneration != context.projectGeneration ||
                copy.path != path)
                return Inspection::Failure(MakeError(Platform::ProjectReadErrors::Stale));
            const auto admitted = SaveArchiveReader{InspectionLimits()}.Read(std::as_bytes(std::span{*copy.text}));
            if (admitted.HasError())
                return Inspection::Failure(RedactSaveDiagnosticError(admitted.ErrorValue()));
            const auto &archive = admitted.Value();
            const auto &header = archive.Header();
            if (header.slot != slot || (expected && *expected != header.slotGeneration))
                return Inspection::Failure(MakeError(SaveErrors::SlotGenerationConflict));
            if (depth == SaveInspectionDepth::Chunks) {
                if (auto verified = VerifyChunks(archive, context); verified.HasError())
                    return Inspection::Failure(verified.ErrorValue());
            }
            if (auto active = Platform::CheckProjectReadContext(context); active.HasError())
                return Inspection::Failure(active.ErrorValue());
            std::uint64_t decodedBytes{};
            for (const auto &entry : archive.Directory().Entries())
                decodedBytes += entry.decodedByteLength;
            return Inspection::Success({.slot = slot,
                                        .generation = header.slotGeneration,
                                        .archiveVersion = archive.Preamble().archiveFormatVersion,
                                        .schemaVersion = archive.Manifest().saveSchemaVersion,
                                        .productVersion = header.productCompatibility,
                                        .participants = archive.Manifest().participants.size(),
                                        .chunks = archive.Directory().Entries().size(),
                                        .archiveBytes = copy.text->size(),
                                        .decodedBytes = decodedBytes,
                                        .signaturePresent = archive.Signature().algorithm != SaveArchiveSignatureAlgorithm::None});
        } catch (const std::bad_alloc &) {
            return Inspection::Failure(MakeError(SaveErrors::ArchiveAllocationFailed));
        }
    }
}  // namespace Horo::Application
