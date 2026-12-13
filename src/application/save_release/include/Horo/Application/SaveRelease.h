#pragma once

/**
 * @file SaveRelease.h
 * @brief Save-owned compatibility gate for frozen runtime release candidates.
 */

#include "Horo/Release/ReleaseCandidateVerification.h"
#include "Horo/Runtime/Save/SaveArchiveReader.h"

namespace Horo::Application {
    /** @brief Explicit policy chosen before release staging. */
    enum class SaveReleaseMigration : std::uint8_t {
        Unsupported,
        Reversible,
        OneWay,
        Confirmed
    };
    /** @brief Expected historical result, independently selected by the release owner. */
    enum class SaveReleaseAction : std::uint8_t {
        Read,
        Migrate,
        Drop
    };

    /** @brief Immutable fixture supplied from trusted historical storage outside the candidate tree. */
    struct SaveReleaseFixture final {
        std::span<const std::byte> bytes;     /**< Borrowed for qualification only. */
        Sha256Digest digest;                  /**< Pinned file identity from the historical inventory. */
        SaveReleaseAction expected{};         /**< Drop requires a separate explicit decision. */
        Runtime::CanonicalStateHash restored; /**< Expected state after successful load or migration. */
    };

    /** @brief Frozen product composition. All borrowed fixture data must outlive the smoke check. */
    struct SaveReleaseProfile final {
        Runtime::SaveCompatibilityPolicy policy;
        Runtime::ArchiveFormatVersion writeArchive;
        Runtime::SaveSchemaVersion writeSchema;
        Runtime::ProductSaveCompatibilityVersion product;
        SaveReleaseMigration migration{};
        Sha256Digest catalog;                 /**< Sealed migration registry identity. */
        std::optional<Sha256Digest> decision; /**< Approved release decision for one-way migration or support withdrawal. */
        std::span<const SaveReleaseFixture> corpus;
    };

    /** @brief Candidate-bound result of an isolated packaged reader invocation. */
    struct SaveReleaseObservation final {
        Sha256Digest manifest;
        Sha256Digest fixture;
        SaveReleaseAction action{};
        Runtime::CanonicalStateHash restored;
    };

    /** @brief Product-owned launch boundary. Never builds or modifies candidate artifacts or live saves. */
    class ISaveReleaseReader {
    public:
        virtual ~ISaveReleaseReader() = default;
        /** @brief Loads a private copy using only the verified packaged product and its sealed composition.
         * @param root Verified artifact tree.
         * @param manifest Exact release identity.
         * @param bytes Borrowed historical input, without expected results.
         * @return Observed outcome or the typed archive, participant, content or migration error.
         */
        [[nodiscard]] virtual Result<SaveReleaseObservation> Observe(const std::filesystem::path &root,
                                                                     const Release::ReleaseArtifactManifest &manifest,
                                                                     std::span<const std::byte> bytes) = 0;
    };

    /** @brief Builds canonical metadata for a runtime-save manifest before signing.
     * @param profile Trusted product declaration and pinned fixture inventory.
     * @return Versioned extension or a typed configuration error.
     */
    [[nodiscard]] Result<Release::ReleaseManifestExtension> SaveReleaseMetadata(const SaveReleaseProfile &profile);

    /** @brief Host-installed probe for ReleaseCandidateSmokeKind::SaveCompatibility. */
    class SaveReleaseProbe final : public Release::IReleaseCandidateSmokeProbe {
    public:
        /** @brief Binds the release owner's immutable declarations and packaged reader for one verification.
         * @param profile Frozen declaration that outlives this probe.
         * @param reader Host adapter that outlives this probe.
         */
        SaveReleaseProbe(const SaveReleaseProfile &profile, ISaveReleaseReader &reader) noexcept : profile_(profile), reader_(reader) {}

        /** @brief Reports the dedicated Save capability. @return SaveCompatibility. */
        [[nodiscard]] Release::ReleaseCandidateSmokeKind Kind() const noexcept override;
        /** @brief Rechecks manifest policy, historical coverage and packaged reader results.
         * @param root Quiescent package root.
         * @param manifest Final release metadata.
         * @return Success only if all pinned historical claims hold.
         */
        [[nodiscard]] Result<void> Check(const std::filesystem::path &root, const Release::ReleaseArtifactManifest &manifest) override;

    private:
        const SaveReleaseProfile &profile_;
        ISaveReleaseReader &reader_;
    };
}  // namespace Horo::Application
