#pragma once

/** @file PhysicsMaterialEditSession.h
 * @brief Owner-thread physical-material editing and detached contact previews.
 */

#include "Horo/Physics/PhysicsMaterialAsset.h"

#include <cstdint>
#include <thread>

namespace Horo::Editor {
    /** @brief Owned comparison, independent of editor lifetime. The draft's revision identifies its baseline only. */
    struct PhysicsMaterialPreview final {
        Physics::PhysicsMaterialAsset source;
        Physics::PhysicsMaterialAsset counterpart;
        Physics::PhysicsMaterialAssetDescriptor draft;
        Physics::PhysicsMaterialContactProperties before;
        Physics::PhysicsMaterialContactProperties after;
    };

    /** @brief A single opening of one material. No document, registry, world, solver or file ownership. */
    class PhysicsMaterialEditSession final {
    public:
        /** @brief Binds a new, unopened session to the current thread. */
        PhysicsMaterialEditSession() = default;
        PhysicsMaterialEditSession(const PhysicsMaterialEditSession &) = delete;
        PhysicsMaterialEditSession &operator=(const PhysicsMaterialEditSession &) = delete;

        /** @brief Pins the validated source once on the constructing thread.
         * @param source Immutable physical material supplied by the owning document.
         * @return Success or a material, lifecycle or affinity error.
         */
        [[nodiscard]] Result<void> Open(const Physics::PhysicsMaterialAsset &source);

        /** @brief Replaces all editable values atomically, retaining the last valid draft on failure.
         * @param draft Candidate with the original identity, schema and source revision.
         * @return Success or a validation, lifecycle or affinity error.
         */
        [[nodiscard]] Result<void> Edit(const Physics::PhysicsMaterialAssetDescriptor &draft);

        /** @brief Compares the contact coefficients before and after the edit, including both sides of self-contact.
         * @param counterpart Pinned second material. The same identity must match the complete opening source.
         * @return Detached contact evidence or a typed material, lifecycle or affinity error.
         */
        [[nodiscard]] Result<PhysicsMaterialPreview> Preview(const Physics::PhysicsMaterialAsset &counterpart) const;

        /** @brief Encodes a changed draft for the host to persist after its own final freshness check.
         * @param current Exact current source, including coefficients and modes, supplied by the host.
         * @param replacementRevision Distinct nonzero authored revision issued by the source owner.
         * @return Owning canonical bytes or a validation, lifecycle or affinity error. No save or rebase occurs.
         */
        [[nodiscard]] Result<Physics::PhysicsMaterialPayload> PrepareSave(const Physics::PhysicsMaterialAsset &current,
                                                                          std::uint64_t replacementRevision) const;

        /** @brief Discards edits and restores the opening source.
         * @return Success or a lifecycle or affinity error.
         */
        [[nodiscard]] Result<void> Reset();

        /** @brief Permanently closes this session and discards draft data. Repeated owner calls are safe.
         * @return Success or a thread affinity error.
         */
        [[nodiscard]] Result<void> Close();

    private:
        /** @brief Checks affinity before mutable session data. @return Success only on the owner of an open session. */
        [[nodiscard]] Result<void> Admit() const;

        const std::thread::id owner_{std::this_thread::get_id()};
        Physics::PhysicsMaterialAsset source_;
        Physics::PhysicsMaterialAsset draft_;
        bool closed_{};
    };
}  // namespace Horo::Editor
