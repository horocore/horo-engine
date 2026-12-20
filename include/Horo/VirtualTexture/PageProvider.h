#pragma once

/**
 * @file PageProvider.h
 * @brief Bounded worker reads from one immutable, verified virtual texture generation.
 */

#include "Horo/Assets/AssetProvider.h"
#include "Horo/Foundation/JobHandle.h"
#include "Horo/VirtualTexture/PageStore.h"
#include "Horo/VirtualTexture/TextureReference.h"

#include <atomic>
#include <memory>
#include <mutex>
#include <optional>

namespace Horo {
    class JobSystem;
}  // namespace Horo

namespace Horo::VirtualTexture {
    /** @brief Process-local admission identity. Reopening identical content creates a distinct provider lifetime. */
    class PageGenerationId final {
    public:
        /** @brief An empty identity never authorizes a read. */
        PageGenerationId() = default;

        /** @brief Returns the persistent texture identity. */
        [[nodiscard]] Assets::AssetId Asset() const noexcept {
            return asset_;
        }

        /** @brief Returns the content identity, reusable across provider lifetimes. */
        [[nodiscard]] Sha256Digest Manifest() const noexcept {
            return manifest_;
        }

        /** @brief Includes the original ownership identity even after its last page lease expires. */
        [[nodiscard]] bool operator==(const PageGenerationId &other) const noexcept {
            return asset_ == other.asset_ && manifest_ == other.manifest_ && SharesOwner(other.owner_);
        }

    private:
        friend class PageProvider;

        /** @brief Compares ownership without acquiring another generation lease. */
        template <typename Owner> [[nodiscard]] bool SharesOwner(const Owner &other) const noexcept {
            return !owner_.owner_before(other) && !other.owner_before(owner_);
        }

        PageGenerationId(Assets::AssetId asset, Sha256Digest manifest, const std::shared_ptr<const void> &owner) noexcept
            : asset_(asset), manifest_(manifest), owner_(owner) {}

        Assets::AssetId asset_{};
        Sha256Digest manifest_{};
        std::weak_ptr<const void> owner_;
    };

    /** @brief Exact identity and per-request decoded byte ceiling supplied by the owning scheduler. */
    struct PageReadRequest final {
        PageGenerationId generation;
        PageCoordinate page;
        std::uint64_t operation{}; /**< Nonzero owner-issued ID echoed on completion. */
        std::size_t maximumResultBytes{};
        bool operator==(const PageReadRequest &) const noexcept = default;
    };

    /** @brief Detached page bytes and operation evidence for the owner's final freshness check. */
    class PageReadResult final {
        friend class PageReadHandle;
        PageReadRequest request_;

        /** @brief Binds the output buffer to the admitted read before decoding. */
        PageReadResult(const PageReadRequest &request, std::size_t extent) : request_(request), bytes(extent) {}

    public:
        /** @brief Returns the original request. A detached completion cannot be relabelled for another generation. */
        [[nodiscard]] const PageReadRequest &Request() const noexcept {
            return request_;
        }

        std::vector<std::byte> bytes; /**< Decoded content owned by this completion. */
    };

    /** @brief Admission and result ceilings shared by page and complete envelope requests. */
    struct PageProviderLimits final {
        std::size_t maximumOutstanding{};
        std::size_t maximumPageBytes{};
        std::size_t maximumAssetBytes{};
        bool operator==(const PageProviderLimits &) const = default;
    };

    /** @brief CPU-side gauges and cumulative denials for one opening. No page or asset metric labels. */
    struct PageReadPressure final {
        std::size_t retainedEnvelopeBytes{};
        std::size_t maximumOutstanding{};
        std::size_t outstanding{};      /**< Page reads and whole artifact loads share this admission pool. */
        std::uint64_t busyRejections{}; /**< Provider capacity only, excluding scheduler denials and validation. */
    };

    /** @brief Detached sampling and storage description for a single verified publication. */
    struct TextureDescriptor final {
        ImportPlan image; /**< Geometry, channel layout, sampling settings and immutable target capabilities. */
        PageGenerationId generation;
        PageCodec codec;
        std::size_t pageBytes{};
        TextureTier tier;
        PageProviderLimits limits;
    };

    /** @brief Trusted selection and bounded inventory supplied by a package or project publication owner. */
    struct PageOpenRequest final {
        Assets::AssetId asset;
        Sha256Digest generation; /**< Complete manifest envelope digest from the publication. */
        Sha256Digest dependencyFingerprint;
        TargetProfile profile;
        Assets::AssetCookLimits limits;       /**< Maximum individual envelope bytes and total asset count. */
        std::size_t maximumGenerationBytes{}; /**< Combined root and pack envelope budget. */
    };

    namespace PageReadErrors {
        /** @brief Provider is retired or the request has already terminated. */
        extern const ErrorCodeDescriptor Closed;
        /** @brief Requested coordinate or artifact does not exist in this generation. */
        extern const ErrorCodeDescriptor Missing;
        /** @brief The selected asset provider failed to supply an envelope. Inspect the cause for recovery policy. */
        extern const ErrorCodeDescriptor Unavailable;
        /** @brief Retry after an outstanding reservation completes or is released. */
        extern const ErrorCodeDescriptor Busy;
    }  // namespace PageReadErrors

    /** @brief Exclusive reservation transferable to a worker. Destruction releases an unconsumed slot. */
    class PageReadHandle final {
    public:
        PageReadHandle(const PageReadHandle &) = delete;
        PageReadHandle &operator=(const PageReadHandle &) = delete;
        PageReadHandle(PageReadHandle &&) noexcept;
        PageReadHandle &operator=(PageReadHandle &&) noexcept;
        ~PageReadHandle();

        /**
         * @brief Consumes the reservation on a worker and verifies only the exact stored range.
         * @return Owned decoded bytes or a typed error. Every terminal path releases admission.
         * @pre The caller has sole access to this handle. Concurrent cancellation uses the supplied token.
         */
        [[nodiscard]] Result<PageReadResult> Complete();

    private:
        friend class PageProvider;
        friend class PageReadJob;
        struct Reservation;
        /** @brief Decodes while the caller continues to hold admission. */
        static Result<PageReadResult> Decode(const Reservation *read);
        explicit PageReadHandle(std::unique_ptr<Reservation> reservation) noexcept;
        std::unique_ptr<Reservation> reservation_;
    };

    class PageProvider;

    /**
     * @brief Observes one CPU read without pinning its provider, worker or output.
     * @details A successful delivery transfers the decoded bytes to the caller. The host must account
     * for those bytes separately until disposal. This signal never releases a World Streaming lease.
     */
    class PageReadRetirement final {
    public:
        /** @brief True after the read reservation and all undelivered output have been destroyed. Never waits. */
        [[nodiscard]] bool IsRetired() const noexcept {
            return retired_ && retired_->load(std::memory_order_acquire);
        }

    private:
        friend class PageReadJob;

        explicit PageReadRetirement(std::shared_ptr<const std::atomic<bool>> retired) noexcept : retired_(std::move(retired)) {}

        std::shared_ptr<const std::atomic<bool>> retired_;
    };

    /** @brief Single-owner CPU job. Abandonment discards output without waiting for a worker. */
    class PageReadJob final {
    public:
        PageReadJob(const PageReadJob &) = delete;
        PageReadJob &operator=(const PageReadJob &) = delete;
        PageReadJob(PageReadJob &&) noexcept = default;
        PageReadJob &operator=(PageReadJob &&other) noexcept;
        /** @brief Requests cancellation of unconsumed work without joining the worker. */
        ~PageReadJob();

        /** @brief Capture before polling or cancellation. Empty on moved, consumed or cancelled handles. */
        [[nodiscard]] std::optional<PageReadRetirement> Retirement() const noexcept;
        /** @brief Returns scheduler progress and terminal evidence, or no snapshot after consumption. */
        [[nodiscard]] std::optional<JobSnapshot> Snapshot() const;
        /** @brief Revokes delivery and requests cancellation without joining. Safe to repeat. */
        void Cancel() noexcept;
        /**
         * @brief Polls once at the owner safe point without waiting or helping a worker.
         * @param active Current provider selected by the owner.
         * @param expected Current pending request, including the owner's operation ID.
         * @return Empty while pending. A page or error consumes the job and releases its output slot.
         * @pre Serialize access to this handle and provider replacement on the owner thread.
         */
        [[nodiscard]] Result<std::optional<PageReadResult>> Poll(const PageProvider &active, const PageReadRequest &expected);

    private:
        friend class PageProvider;
        struct Operation;

        explicit PageReadJob(std::shared_ptr<Operation> operation) noexcept : operation_(std::move(operation)) {}

        std::shared_ptr<Operation> operation_;
    };

    /** @brief Thread-safe in-memory provider pinned to one generation. No mutable selector or path lookup. */
    class PageProvider final : public Assets::IAssetProvider {
    public:
        /**
         * @brief Checks a sealed generation against the host-selected publication before serving requests.
         * @param published Bounded Assets provider pinned to one published generation or package for this call.
         * @param generation Shared immutable root and pack bytes.
         * @param limits Nonzero concurrency, decoded page and full envelope limits.
         * @param cancellation Stop signal rechecked between publication reads.
         * @return A provider retaining only verified texture artifacts, or a typed rejection.
         * @pre Call on a worker. Verification loads one full envelope at a time through the supplied authority.
         */
        [[nodiscard]] static Result<std::shared_ptr<PageProvider>> Create(const Assets::IAssetProvider &published,
                                                                          PageGenerationLease generation, PageProviderLimits limits,
                                                                          const CancellationToken &cancellation = {});
        /**
         * @brief Opens a published generation without source pixels, cache access or a prior cook lease.
         * @param published Host provider pinned for this call and bounded at the I/O boundary.
         * @param request Trusted manifest identity, active profile and inventory limits.
         * @param limits Admission and read limits for the returned provider.
         * @param cancellation Stop signal checked between artifact loads and page decodes.
         * @return An independent immutable provider after every pack and range verifies, or a typed failure.
         * @pre Call on a worker. The owner checks selection freshness before installing the result.
         */
        [[nodiscard]] static Result<std::shared_ptr<PageProvider>> Open(const Assets::IAssetProvider &published,
                                                                        const PageOpenRequest &request, PageProviderLimits limits,
                                                                        const CancellationToken &cancellation = {});
        ~PageProvider() override;

        /** @brief Samples independent counters without acquiring a reservation. Empty after shutdown. */
        [[nodiscard]] std::optional<PageReadPressure> ReadPressure() const noexcept;

        /** @brief Captures the current read identity without retaining any page bytes. Empty after shutdown. */
        [[nodiscard]] PageGenerationId Identity() const noexcept;

        /**
         * @brief Checks a detached worker result immediately before accepting it at the owner's safe point.
         * @param expected Current request from the owner's pending operation table.
         * @param result Original completion delivered by the worker.
         * @return True only for this live provider, exact request and complete page extent.
         */
        [[nodiscard]] bool Matches(const PageReadRequest &expected, const PageReadResult &result) const noexcept;

        /**
         * @brief Resolves a durable texture slot against the current sealed metadata without source pixels.
         * @param reference Required asset, sampling intent and tier from the owning document.
         * @param admitted Host-qualified tier for this composition.
         * @return Owned descriptor or an identity, compatibility or lifecycle failure.
         * @details Call during binding preparation. The result keeps no provider or page data alive.
         */
        [[nodiscard]] Result<TextureDescriptor> Describe(const TextureReference &reference, TextureTier admitted) const;

        /**
         * @brief Rechecks a prepared descriptor against the live publication immediately before binding.
         * @param descriptor Detached value returned by Describe.
         * @param reference Current slot from the owning document.
         * @param admitted Current host-qualified tier.
         * @return Success for exact metadata and limits, or a stale, compatibility or lifecycle error.
         * @details Call on the active provider at the owner's safe point. No page capacity is reserved.
         */
        [[nodiscard]] Result<void> ValidateDescriptor(const TextureDescriptor &descriptor, const TextureReference &reference,
                                                      TextureTier admitted) const;

        /**
         * @brief Checks one pending page against the current generation without reserving provider capacity.
         * @param request Exact generation, coordinates, operation and decoded byte ceiling.
         * @return Success for a readable page or a typed rejection. BeginRead rechecks before admission.
         */
        [[nodiscard]] Result<void> ValidateRead(const PageReadRequest &request) const;

        /**
         * @brief Reserves one exact page without decoding or waiting for worker capacity.
         * @param request Generation, coordinates, operation and limit copied for the worker.
         * @param cancellation Shared stop signal retained by the handle.
         * @return A move-only reservation or an immediate admission error.
         */
        [[nodiscard]] Result<PageReadHandle> BeginRead(PageReadRequest request, CancellationToken cancellation = {}) const;
        /**
         * @brief Reserves a page through delivery and schedules its verification and decode.
         * @param jobs Host-owned bounded CPU scheduler with nonblocking background admission.
         * @param request Exact operation identity and output ceiling.
         * @param cancellation Parent signal observed through owner delivery.
         * @return Exclusive job or a typed provider or scheduler admission error.
         */
        [[nodiscard]] Result<PageReadJob> ReadAsync(const JobSystem &jobs, PageReadRequest request,
                                                    CancellationToken cancellation = {}) const;
        /** @copydoc Assets::IAssetProvider::Exists */
        [[nodiscard]] Result<bool> Exists(Assets::AssetId id, const CancellationToken &cancellation) const override;
        /** @copydoc Assets::IAssetProvider::Load */
        [[nodiscard]] Result<std::vector<std::uint8_t>> Load(Assets::AssetId id, const CancellationToken &cancellation) const override;
        /** @brief Rejects new work and invalidates outstanding results without joining any worker. */
        void Shutdown() noexcept;

    private:
        friend class PageReadHandle;
        friend class PageProviderSlot;
        /** @brief Exact retained envelope charge for overlap admission. */
        [[nodiscard]] std::size_t RetainedEnvelopeBytes() const noexcept;
        struct State;
        /** @brief Indexes a sealed generation, optionally comparing an existing lease with a publication. */
        static Result<std::shared_ptr<PageProvider>> Admit(PageGenerationLease generation, PageProviderLimits limits,
                                                           const CancellationToken &cancellation, const Assets::IAssetProvider *compare);
        explicit PageProvider(std::shared_ptr<State> state) noexcept;
        /** @brief Pins the active generation without holding the provider lock during reads. */
        [[nodiscard]] std::shared_ptr<State> AcquireState() const noexcept;
        mutable std::mutex stateMutex_;
        std::shared_ptr<State> state_;
    };
}  // namespace Horo::VirtualTexture
