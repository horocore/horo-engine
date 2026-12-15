#pragma once

/** @file UiRenderSnapshot.h
 * @brief Runtime UI tree-to-paint extraction and publication.
 */
#include "Horo/Runtime/Ui/UiLayout.h"
#include "Horo/Runtime/Ui/UiPaintSnapshot.h"
#include "Horo/Runtime/Ui/UiStyle.h"

#include <cstdint>
#include <memory>

namespace Horo::Runtime::Ui {
    class UiAnimationFrameLease;
    inline constexpr std::uint32_t MaximumUiRenderSnapshotsInFlight = 64;

    /** @brief Load-time bounds and exact view identity for one allocation-free extraction store. */
    struct UiRenderExtractorDescriptor final {
        UiRenderViewId view;                 /**< Exact Horo view incarnation owned by this extractor. */
        UiRenderSnapshotLimits limits;       /**< Maximum capacity reserved in every storage slot. */
        std::uint32_t concurrentSnapshots{}; /**< Simultaneously leased snapshot slots. */
        bool measureCpuWork{};               /**< Samples projection extraction attempts on the owner thread. */

        /** @brief Validates view identity, table limits, and the bounded slot count. @return Whether this store can be created. */
        [[nodiscard]] bool IsValid() const noexcept;
    };

    /** @brief Explicit admission lifecycle for one render extraction store. */
    enum class UiRenderExtractorState : std::uint8_t {
        Active,
        Closed,
    };

    /**
     * @brief Owner-thread bounded store that publishes allocation-free immutable per-view snapshots.
     * @details Creation reserves every table in every slot. Extract performs a bounded scan and never blocks, allocates fallback
     *          storage, or overwrites a leased slot. Close stops admission while existing snapshots remain valid and drain normally.
     */
    class UiRenderExtractor final {
    public:
        /**
         * @brief Allocates all storage required by one exact view before frame-hot extraction begins.
         * @param descriptor Exact view, per-slot table limits, and simultaneous snapshot bound.
         * @return Active extractor or a typed identity/capacity failure.
         * @pre Called exactly once by the Runtime UI view owner for descriptor.view.
         */
        [[nodiscard]] static Result<UiRenderExtractor> Create(const UiRenderExtractorDescriptor &descriptor);
        /** @brief Closes extraction admission; outstanding snapshots keep their slots alive. */
        ~UiRenderExtractor();
        /** @brief Transfers an extraction store. @param other Extractor whose ownership is transferred. */
        UiRenderExtractor(UiRenderExtractor &&) noexcept;
        /** @brief Replaces this store by transfer. @param other Extractor whose ownership is transferred. @return This extractor. */
        UiRenderExtractor &operator=(UiRenderExtractor &&) noexcept;
        UiRenderExtractor(const UiRenderExtractor &) = delete;
        UiRenderExtractor &operator=(const UiRenderExtractor &) = delete;

        /**
         * @brief Validates and copies one complete ordered extraction transaction into a free preallocated slot.
         * @param tree Exact active retained tree supplying identity and residency evidence.
         * @param descriptor Exact view, source revisions, strictly increasing output revision, and requested bounds.
         * @param projection Complete non-owning projection copied by the transaction.
         * @return Complete snapshot lease or a typed validation, exhaustion, capacity, or lifecycle failure.
         * @pre Calls for one extractor are serialized on its owner thread.
         */
        [[nodiscard]] Result<UiRenderSnapshot> Extract(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                       const UiRenderProjection &projection);
        /**
         * @brief Extracts a real animation publication and retains its exact canonical generation through every snapshot reader.
         * @param tree Exact tree retained by frame; numerically equal independent trees are rejected.
         * @param descriptor Exact source and interaction revisions matching frame.
         * @param projection Complete ordered projection copied into preallocated storage.
         * @param frame Committed VariableUpdate publication; load-time baselines are rejected.
         * @return Snapshot or typed lineage, lifecycle, validation or capacity failure.
         * @details Geometry and queued native readers transitively retain this frame. The last reader releases its pin even
         *          while extractor and geometry pools remain alive. Admission is owner-thread serialized; successful extraction does not
         * allocate.
         */
        [[nodiscard]] Result<UiRenderSnapshot> Extract(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                       const UiRenderProjection &projection, const UiAnimationFrameLease &frame);
        /** @brief Copies a fully validated potential-role projection for load-time native program preparation only.
         * @param tree Exact private canonical source. @param descriptor Complete identity and bounded table policy.
         * @param projection Actual baseline presentation. @return Immutable prototype or the same typed extraction failure.
         * @details Geometry upload and normal render submission reject this issuance; Extract remains the real-frame route.
         */
        [[nodiscard]] Result<UiRenderSnapshot> ExtractPrototype(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                                const UiRenderProjection &projection);
        /** @brief Idempotently stops new extraction without invalidating live snapshot leases. */
        void Close() noexcept;
        /** @brief Reports whether no snapshot slot is currently leased. @return True after every snapshot copy retires. */
        [[nodiscard]] bool IsDrained() const noexcept;
        /** @brief Returns the current admission lifecycle. @return Active or Closed. */
        [[nodiscard]] UiRenderExtractorState State() const noexcept;
        /** @brief Reads lifetime extraction timing on the owner thread. @return Disabled evidence after move. */
        [[nodiscard]] UiCpuWorkStatistics CpuWorkStatistics() const noexcept;

    private:
        enum class Purpose : std::uint8_t {
            Presentation,
            Preparation
        };

        struct Storage;
        explicit UiRenderExtractor(std::unique_ptr<Storage> storage) noexcept;
        /** @brief Publishes one validated slot with its purpose and optional source pin before issuing a reader. */
        [[nodiscard]] Result<UiRenderSnapshot> PublishSnapshot(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                               const UiRenderProjection &projection, Purpose purpose,
                                                               const UiAnimationFrameLease *sourceFrame = nullptr);
        std::unique_ptr<Storage> storage_;
    };
}  // namespace Horo::Runtime::Ui
