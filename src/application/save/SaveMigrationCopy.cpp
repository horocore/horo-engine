#include "Horo/Application/SaveMigrationCopy.h"

#include "Horo/Foundation/Logging/LogContext.h"
#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <limits>
#include <new>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using Preview = Result<SaveUpgradePreview>;
        using Publication = Result<SaveSlotLifecycleResult>;

        struct Prepared final {
            ValidatedSaveArchive archive;
            SaveMigrationPlan plan;
            SaveMigrationSource source;
            SaveUpgradeDetails preview;
            ImmutableSaveArchive original;
        };

        using Preparation = Result<Prepared>;

        /** @brief Build a fresh callback-free receipt from the pinned catalog and trusted planner. */
        Preparation Prepare(const SaveUpgradeContext &context, const SaveSlotLifecycleTarget &target, SaveGameSlotId destination,
                            const CancellationToken &stop) {
            if (!destination.IsValid() || destination == target.address.slot || !target.generation ||
                context.policy > SaveUpgradePolicy::OneWay || !context.registry.IsValid())
                return Preparation::Failure(MakeError(SaveErrors::CommandDenied));
            const auto &access = target.address.namespaceAccess;
            const auto index = context.slots.List(access);
            if (index.HasError())
                return Preparation::Failure(index.ErrorValue());
            if (target.catalogRevision != index.Value().revision || std::ranges::any_of(index.Value().entries, [&](const auto &entry) {
                return entry.publication.slot == destination;
            }))
                return Preparation::Failure(MakeError(SaveErrors::CommandStale));
            const auto limit = static_cast<std::size_t>(
                std::min<std::uint64_t>(context.limits.maximumArchiveBytes, std::numeric_limits<std::size_t>::max()));
            auto exported = context.slots.ExportVerified(target, limit, stop);
            if (exported.HasError())
                return Preparation::Failure(exported.ErrorValue());
            auto input = SaveArchiveReader{}.Read(exported.Value().archive.bytes);
            if (input.HasError())
                return Preparation::Failure(input.ErrorValue());
            const auto &archive = input.Value();
            const auto &policy = context.support.compatibility;
            const auto decision =
                EvaluateSaveCompatibility(archive.Preamble().archiveFormatVersion, archive.Header(), archive.Manifest(), policy);
            if (decision.disposition != SaveCompatibilityDisposition::MigrationRequired)
                return Preparation::Failure(MakeError(SaveErrors::MigrationSourceUnsupported));

            SaveMigrationSource source{.archiveFormatVersion = archive.Preamble().archiveFormatVersion,
                                       .saveSchemaVersion = archive.Manifest().saveSchemaVersion,
                                       .productCompatibility = archive.Header().productCompatibility};
            for (const auto &participant : archive.Manifest().participants)
                source.participants.push_back(
                    {.participant = participant.participant, .schemaVersion = participant.schemaVersion, .required = participant.required});
            // The planner requires verified evidence for every opaque owner. Preserve it once per pinned
            // read, before planning, without invoking transforms or decoding gameplay records for preview.
            if (auto unknown = RetainUnknownSaveData(archive, policy, source, context.limits.maximumTotalPayloadBytes); unknown.HasError())
                return Preparation::Failure(unknown.ErrorValue());
            auto planned = context.registry.Plan(source, context.support, context.limits);
            if (planned.HasError())
                return Preparation::Failure(planned.ErrorValue());
            const auto &plan = planned.Value();
            SaveUpgradeDetails preview{access.expected,
                                       access.expectedRevision,
                                       target.catalogRevision,
                                       target.address.slot,
                                       *target.generation,
                                       archive.Integrity().archiveContent,
                                       archive.Header().baseScene,
                                       destination,
                                       context.policy,
                                       context.importSource,
                                       plan.registryGeneration,
                                       plan.registryIdentity,
                                       plan.routeIdentity,
                                       plan.estimatedWork,
                                       {}};
            for (const auto &step : plan.definitions)
                preview.steps.push_back(std::visit([](const auto &definition) {
                    return definition.id;
                }, step));
            return Preparation::Success({std::move(input).Value(), std::move(planned).Value(), std::move(source), std::move(preview),
                                         std::move(exported).Value().archive});
        }

        /** @brief Stage decoded records only after fresh consent. Unknown optional frames stay opaque. */
        Result<SaveMigrationCandidate> Transform(const SaveUpgradeContext &context, Prepared &prepared) {
            const auto &policy = context.support.compatibility;
            auto &source = prepared.source;
            if (auto records = RetainVerifiedSaveRecords(prepared.archive, policy, source, context.limits); records.HasError())
                return Result<SaveMigrationCandidate>::Failure(records.ErrorValue());
            source.archiveBytes = *prepared.original.bytes;
            return SaveMigrationExecutor::Migrate(source, prepared.plan, context.limits);
        }

        /** @brief Reject finalizers that retained old version axes, lost a required record, or changed historical scope. */
        Result<void> VerifyOutput(const Prepared &input, const SaveMigrationCandidate &candidate, const ValidatedSaveArchive &copy,
                                  const SaveCompatibilityPolicy &policy) {
            const auto &before = input.archive.Header();
            const auto &after = copy.Header();
            if (before.project != after.project || before.world != after.world || before.baseScene != after.baseScene ||
                before.product != after.product || before.environment != after.environment || before.profile != after.profile ||
                before.user != after.user || before.slot != after.slot ||
                candidate.archiveFormatVersion != copy.Preamble().archiveFormatVersion ||
                candidate.saveSchemaVersion != copy.Manifest().saveSchemaVersion ||
                candidate.productCompatibility != after.productCompatibility ||
                candidate.participants.size() != copy.Manifest().participants.size() ||
                EvaluateSaveCompatibility(copy.Preamble().archiveFormatVersion, after, copy.Manifest(), policy).disposition !=
                    SaveCompatibilityDisposition::DirectRead)
                return Result<void>::Failure(MakeError(SaveErrors::MigrationCandidateInvalid));
            for (std::size_t i = 0; i < candidate.participants.size(); ++i) {
                const auto &expected = candidate.participants[i];
                const auto &actual = copy.Manifest().participants[i];
                if (actual.participant != expected.participant || actual.schemaVersion != expected.schemaVersion ||
                    actual.required != expected.required ||
                    actual.chunks.size() != expected.records.size() + expected.preservedChunks.size())
                    return Result<void>::Failure(MakeError(SaveErrors::MigrationCandidateInvalid));
                for (const auto &record : expected.records) {
                    const auto decoded = copy.SelectChunk(record.record);
                    if (decoded.HasError() || !decoded.Value() || *decoded.Value() != record.payload ||
                        !std::ranges::binary_search(actual.chunks, record.record))
                        return Result<void>::Failure(MakeError(SaveErrors::MigrationCandidateInvalid));
                }
            }
            return VerifyUnknownDataRoundTrip(input.archive, copy, policy, MaximumSaveMigrationTotalPayloadBytes);
        }
    }  // namespace

    /** @copydoc PreviewSaveUpgrade */
    Result<SaveUpgradePreview> PreviewSaveUpgrade(const SaveUpgradeContext &context, const SaveSlotLifecycleTarget &source,
                                                  SaveGameSlotId destination, const CancellationToken &cancellation) {
        try {
            auto prepared = Prepare(context, source, destination, cancellation);
            if (prepared.HasError())
                return Preview::Failure(prepared.ErrorValue());
            return Preview::Success(SaveUpgradePreview{std::move(prepared).Value().preview});
        } catch (const std::bad_alloc &) {
            return Preview::Failure(MakeError(SaveErrors::MigrationAllocationFailed));
        }
    }

    /** @copydoc CommitSaveUpgrade */
    Result<SaveSlotLifecycleResult> CommitSaveUpgrade(const SaveUpgradeContext &context, const SaveUpgradePreview &consent, bool confirmed,
                                                      const SaveUpgradeWriter &writer, const CancellationToken &cancellation) {
        if (!confirmed || !writer)
            return Publication::Failure(MakeError(SaveErrors::CommandDenied));
        try {
            const auto &preview = consent.Details();
            const SaveNamespaceAccessRequest access{preview.scope, preview.bindingRevision};
            auto prepared = Prepare(context, {{access, preview.original}, preview.catalogRevision, preview.generation}, preview.destination,
                                    cancellation);
            if (prepared.HasError())
                return Publication::Failure(prepared.ErrorValue());
            auto input = std::move(prepared).Value();
            if (input.preview != preview)
                return Publication::Failure(MakeError(SaveErrors::CommandStale));
            if (cancellation.IsCancellationRequested())
                return Publication::Failure(MakeError(SaveErrors::OperationCancelled));
            const auto migrated = Transform(context, input);
            if (migrated.HasError())
                return Publication::Failure(migrated.ErrorValue());
            if (cancellation.IsCancellationRequested())
                return Publication::Failure(MakeError(SaveErrors::OperationCancelled));
            auto written = [&] {
                const Log::ScopedDiagnosticSuppression suppress;
                return writer(input.archive, migrated.Value());
            }();
            if (written.HasError())
                return Publication::Failure(written.ErrorValue());
            if (!written.Value().bytes || written.Value().bytes->size() > context.limits.maximumArchiveBytes)
                return Publication::Failure(MakeError(SaveErrors::MigrationLimitExceeded));
            const auto copy = SaveArchiveReader{}.Read(written.Value().bytes);
            if (copy.HasError())
                return Publication::Failure(copy.ErrorValue());
            if (auto valid = VerifyOutput(input, migrated.Value(), copy.Value(), context.support.compatibility); valid.HasError())
                return Publication::Failure(valid.ErrorValue());
            return context.slots.ImportVerified({.kind = SaveSlotLifecycleKind::Import,
                                                 .source = {{access, preview.destination}, preview.catalogRevision, {}},
                                                 .imported = std::move(written).Value(),
                                                 .importSource = context.importSource},
                                                preview.original, cancellation);
        } catch (const std::bad_alloc &) {
            return Publication::Failure(MakeError(SaveErrors::MigrationAllocationFailed));
        } catch (...) {
            return Publication::Failure(MakeError(SaveErrors::MigrationStepFailed));
        }
    }
}  // namespace Horo::Application
