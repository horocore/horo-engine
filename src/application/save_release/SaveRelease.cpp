#include "Horo/Application/SaveRelease.h"

#include "Horo/Runtime/Save/SaveErrors.h"

#include <algorithm>
#include <array>
#include <map>
#include <new>
#include <nlohmann/json.hpp>
#include <set>
#include <vector>

namespace Horo::Application {
    namespace {
        using namespace Runtime;
        using Json = nlohmann::ordered_json;
        using Metadata = Result<Release::ReleaseManifestExtension>;
        using Versions = std::set<std::uint32_t>;
        constexpr std::array MigrationNames{"Unsupported", "AutomaticReversible", "AutomaticOneWay", "ExplicitConfirmation"};
        constexpr std::array Actions{"Read", "Migrate", "Drop"};
        constexpr std::size_t MaximumFixtures = 256;
        constexpr std::size_t MaximumCorpusBytes = 512U << 20U;

        /** @brief Keeps independent direct and migration ranges explicit in the signed extension. */
        template <typename Tag> Json Support(const SaveVersionSupport<Tag> &support) {
            Json output{{"direct", {support.direct.minimum.Value(), support.direct.maximum.Value()}}};
            if (const auto &range = support.migrationSource)
                output["migrationSource"] = {range->minimum.Value(), range->maximum.Value()};
            return output;
        }

        /** @brief Requires evidence for every claimed version without iterating an untrusted version interval. */
        template <typename Tag> bool Covered(const Versions &observed, const SaveVersionSupport<Tag> &support) {
            const auto complete = [&](const SaveVersionRange<Tag> &range) {
                if (!range.minimum.IsValid() || range.maximum < range.minimum)
                    return false;
                const auto count = std::distance(observed.lower_bound(range.minimum.Value()), observed.upper_bound(range.maximum.Value()));
                return static_cast<std::uint64_t>(count) == 1ULL + range.maximum.Value() - range.minimum.Value();
            };
            return complete(support.direct) && (!support.migrationSource || complete(*support.migrationSource));
        }

        /** @brief Historical claims are independent per axis. Dropped fixtures never satisfy a readability claim. */
        struct Coverage final {
            Versions archives, schemas, products;
            std::map<SaveParticipantId, Versions> participants;

            void Include(const ValidatedSaveArchive &archive) {
                archives.insert(archive.Preamble().archiveFormatVersion.Value());
                schemas.insert(archive.Manifest().saveSchemaVersion.Value());
                products.insert(archive.Header().productCompatibility.Value());
                for (const auto &participant : archive.Manifest().participants)
                    participants[participant.participant].insert(participant.schemaVersion.Value());
            }

            Result<void> Verify(const SaveCompatibilityPolicy &policy) const {
                if (!Covered(archives, policy.archiveVersions) || !Covered(schemas, policy.saveSchemaVersions) ||
                    !Covered(products, policy.productVersions))
                    return Result<void>::Failure(MakeError(SaveErrors::MigrationPathMissing));
                for (const auto &participant : policy.participants) {
                    const auto found = participants.find(participant.participant);
                    if (participant.required && (found == participants.end() || !Covered(found->second, participant.versions)))
                        return Result<void>::Failure(MakeError(SaveErrors::RestoreParticipantIncomplete));
                }
                return Result<void>::Success();
            }
        };

        /** @brief Match historical expectations to the production compatibility evaluator before launching any product. */
        Result<void> Admit(const SaveReleaseProfile &profile, const SaveReleaseFixture &fixture, Coverage &coverage) {
            if (ComputeSha256(fixture.bytes) != fixture.digest)
                return Result<void>::Failure(MakeError(SaveErrors::ArchiveContentHashMismatch));
            auto input = SaveArchiveReader{}.Read(fixture.bytes);
            if (input.HasError())
                return Result<void>::Failure(input.ErrorValue());
            const auto &archive = input.Value();
            const auto decision =
                EvaluateSaveCompatibility(archive.Preamble().archiveFormatVersion, archive.Header(), archive.Manifest(), profile.policy);
            if (decision.reason == SaveCompatibilityReason::InvalidMetadata)
                return Result<void>::Failure(MakeError(SaveErrors::ArchiveManifestInvalid));
            if (fixture.expected == SaveReleaseAction::Drop && decision.disposition == SaveCompatibilityDisposition::Rejected)
                return Result<void>::Success();
            if (decision.disposition == SaveCompatibilityDisposition::Rejected)
                return Result<void>::Failure(
                    MakeError(decision.participant ? SaveErrors::RestoreParticipantInvalid : SaveErrors::MigrationSourceUnsupported));
            const auto expected =
                decision.disposition == SaveCompatibilityDisposition::DirectRead ? SaveReleaseAction::Read : SaveReleaseAction::Migrate;
            if (fixture.expected != expected)
                return Result<void>::Failure(MakeError(SaveErrors::MigrationPlanInvalid));
            if (expected == SaveReleaseAction::Read && fixture.restored != archive.Manifest().canonicalState)
                return Result<void>::Failure(MakeError(SaveErrors::CanonicalStateHashMismatch));
            coverage.Include(archive);
            return Result<void>::Success();
        }

        /** @brief Encodes the pinned test matrix separately so fixture paths and payloads never enter release metadata. */
        Result<Sha256Digest> CorpusDigest(const SaveReleaseProfile &profile) {
            using Digest = Result<Sha256Digest>;
            std::set<Sha256Digest> seen;
            Json inventory = Json::array();
            std::size_t remaining = MaximumCorpusBytes;
            for (const auto &item : profile.corpus) {
                if (item.bytes.empty() || item.bytes.size() > remaining || !seen.insert(item.digest).second ||
                    static_cast<std::size_t>(item.expected) >= Actions.size())
                    return Digest::Failure(MakeError(SaveErrors::ArchiveManifestInvalid));
                remaining -= item.bytes.size();
                if (item.expected == SaveReleaseAction::Drop && !profile.decision)
                    return Digest::Failure(MakeError(SaveErrors::MigrationPlanInvalid));
                if (item.expected == SaveReleaseAction::Migrate && profile.migration == SaveReleaseMigration::Unsupported)
                    return Digest::Failure(MakeError(SaveErrors::MigrationPathMissing));
                if ((item.expected == SaveReleaseAction::Drop) != (item.restored.value == Sha256Digest{}))
                    return Digest::Failure(MakeError(SaveErrors::CanonicalStateHashMismatch));
                inventory.push_back(
                    {FormatSha256(item.digest), Actions[static_cast<std::size_t>(item.expected)], FormatSha256(item.restored.value)});
            }
            const auto text = inventory.dump();
            return Digest::Success(ComputeSha256(std::as_bytes(std::span{text})));
        }

        /** @brief Project only stable semantic version metadata into the release extension. */
        Json Declaration(const SaveReleaseProfile &profile, const Sha256Digest &digest) {
            const auto &policy = profile.policy;
            const auto &products = policy.productVersions;
            const auto minimum =
                products.migrationSource ? std::min(products.direct.minimum, products.migrationSource->minimum) : products.direct.minimum;
            Json data{{"productSaveCompatibilityVersion", profile.product.Value()},
                      {"writeArchiveFormatVersion", profile.writeArchive.Value()},
                      {"writeSaveSchemaVersion", profile.writeSchema.Value()},
                      {"minimumSupportedProductSaveCompatibilityVersion", minimum.Value()},
                      {"archive", Support(policy.archiveVersions)},
                      {"schema", Support(policy.saveSchemaVersions)},
                      {"product", Support(products)},
                      {"forwardReadPolicy", "Reject"},
                      {"migrationPolicy", MigrationNames[static_cast<std::size_t>(profile.migration)]},
                      {"migrationCatalog", FormatSha256(profile.catalog)},
                      {"supportedFeatureFlags", policy.supportedFeatureFlagsMask},
                      {"corpusDigest", FormatSha256(digest)},
                      {"fixtureCount", profile.corpus.size()}};
            if (profile.decision)
                data["decision"] = FormatSha256(*profile.decision);
            data["participants"] = Json::array();
            for (const auto &owner : policy.participants) {
                Json deps = Json::array();
                for (const auto &dep : owner.requiredDependencies)
                    deps.push_back(dep.Value());
                data["participants"].push_back({{"id", owner.participant.Value()},
                                                {"required", owner.required},
                                                {"versions", Support(owner.versions)},
                                                {"dependencies", std::move(deps)}});
            }
            data["droppableUnknownParticipants"] = Json::array();
            for (const auto &owner : policy.droppableUnknownParticipants)
                data["droppableUnknownParticipants"].push_back(owner.Value());
            return data;
        }
    }  // namespace

    /** @copydoc SaveReleaseMetadata */
    Result<Release::ReleaseManifestExtension> SaveReleaseMetadata(const SaveReleaseProfile &profile) {
        const auto &policy = profile.policy;
        if (!policy.archiveVersions.direct.Contains(profile.writeArchive) ||
            !policy.saveSchemaVersions.direct.Contains(profile.writeSchema) || !policy.productVersions.direct.Contains(profile.product) ||
            profile.catalog == Sha256Digest{} || static_cast<std::size_t>(profile.migration) >= MigrationNames.size() ||
            (profile.migration == SaveReleaseMigration::OneWay && !profile.decision) || profile.decision == Sha256Digest{} ||
            profile.corpus.empty() || profile.corpus.size() > MaximumFixtures ||
            policy.participants.size() > SaveArchiveMetadataLimits{}.maximumParticipants)
            return Metadata::Failure(MakeError(SaveErrors::MigrationDefinitionInvalid));
        try {
            const auto digest = CorpusDigest(profile);
            if (digest.HasError())
                return Metadata::Failure(digest.ErrorValue());
            auto text = Declaration(profile, digest.Value()).dump();
            if (text.size() > 16'384)
                return Metadata::Failure(MakeError(SaveErrors::ArchiveMetadataLimitExceeded));
            return Metadata::Success({"horo.saveCompatibility", 1, std::move(text)});
        } catch (const std::bad_alloc &) {
            return Metadata::Failure(MakeError(SaveErrors::ArchiveAllocationFailed));
        }
    }

    /** @copydoc SaveReleaseProbe::Kind */
    Release::ReleaseCandidateSmokeKind SaveReleaseProbe::Kind() const noexcept {
        return Release::ReleaseCandidateSmokeKind::SaveCompatibility;
    }

    /** @copydoc SaveReleaseProbe::Check */
    Result<void> SaveReleaseProbe::Check(const std::filesystem::path &root, const Release::ReleaseArtifactManifest &manifest) {
        auto expected = SaveReleaseMetadata(profile_);
        if (expected.HasError())
            return Result<void>::Failure(expected.ErrorValue());
        const auto &extensions = manifest.Data().extensions;
        if (std::ranges::find(extensions, expected.Value()) == extensions.end())
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::ArchiveExtensionInvalid));
        try {
            // The product launcher may refresh the host inventory during a check. Retain the signed
            // expectations before its first callback, and own only one disposable input at a time.
            const std::vector<SaveReleaseFixture> inventory(profile_.corpus.begin(), profile_.corpus.end());
            const auto candidate = manifest.Digest();
            Coverage coverage;
            for (const auto &fixture : inventory)
                if (auto admitted = Admit(profile_, fixture, coverage); admitted.HasError())
                    return admitted;
            if (auto verified = coverage.Verify(profile_.policy); verified.HasError())
                return verified;
            for (const auto &fixture : inventory) {
                const std::vector<std::byte> input(fixture.bytes.begin(), fixture.bytes.end());
                if (ComputeSha256(input) != fixture.digest || manifest.Digest() != candidate)
                    return Result<void>::Failure(MakeError(Runtime::SaveErrors::ArchiveContentHashMismatch));
                const auto observed = reader_.Observe(root, manifest, input);
                if (observed.HasError())
                    return Result<void>::Failure(observed.ErrorValue());
                const auto &result = observed.Value();
                if (result.manifest != candidate || manifest.Digest() != candidate || result.fixture != fixture.digest)
                    return Result<void>::Failure(MakeError(Runtime::SaveErrors::ArchiveContentHashMismatch));
                if (result.action != fixture.expected)
                    return Result<void>::Failure(MakeError(Runtime::SaveErrors::MigrationCandidateInvalid));
                if (result.restored != fixture.restored)
                    return Result<void>::Failure(MakeError(Runtime::SaveErrors::CanonicalStateHashMismatch));
            }
            return Result<void>::Success();
        } catch (const std::bad_alloc &) {
            return Result<void>::Failure(MakeError(Runtime::SaveErrors::ArchiveAllocationFailed));
        }
    }
}  // namespace Horo::Application
